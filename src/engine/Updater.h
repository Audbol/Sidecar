#pragma once

#include "engine/EventLog.h"

#include <juce_core/juce_core.h>
#include <juce_data_structures/juce_data_structures.h>
#include <juce_events/juce_events.h>

#include <atomic>
#include <map>
#include <memory>
#include <optional>
#include <vector>

/** The updater: it finds a newer release of Sidecar and, on a Windows copy the
    installer put there, downloads that release's installer, checks it against the
    release's SHA256SUMS.txt and runs it. Everywhere else (the portable Windows zip,
    macOS, Linux and the Raspberry Pi, Android) it offers the release page instead.

    Releases are read from the public release list, so it sees only published
    releases: test builds are private drafts and never offered. Pre-releases are
    offered only with OFFER PRE-RELEASES on (updates::prefs::preReleases).

    At start-up it checks at most once a day (CHECK FOR UPDATES AT START-UP), in the
    background; what it finds is kept in the settings and offered at the next start,
    after the start-up notice (ui/UpdateFlow.h): never with a pop-up during a show.
    SETUP > SIDECAR > UPDATES (and the Universal Mixer's PREFERENCES) check now. */
namespace livedaw::updates
{

/** The release list (newest first) and the page people download from. */
inline constexpr const char* kReleasesApi = "https://api.github.com/repos/Audbol/Sidecar/releases?per_page=30";
inline constexpr const char* kReleasesPage = "https://github.com/Audbol/Sidecar/releases";
/** The checksum file every release carries (CI's Publish release job writes it). */
inline constexpr const char* kChecksumsAsset = "SHA256SUMS.txt";
/** The end of the Windows installer's name (Sidecar-<version>-Windows-x64-Setup.exe). */
inline constexpr const char* kInstallerSuffix = "-Windows-x64-Setup.exe";

/** The updater's app settings. */
namespace prefs
{
    constexpr const char* checkAtStartup = "update.checkAtStartup"; // bool, default true
    constexpr const char* preReleases = "update.preReleases";       // bool, default false
    constexpr const char* lastCheck = "update.lastCheck";           // ms since 1970 of the last check that got an answer
    constexpr const char* found = "update.found";                   // the newest release that check found (JSON), or none
    constexpr const char* foundPre = "update.foundPreRelease";      // the newest release or pre-release it found, or none
    constexpr const char* skipped = "update.skipped";               // the version SKIP THIS VERSION turned down
} // namespace prefs

/** The version this build is (the release tag it was built from, without its v). */
juce::String currentVersion();

//==============================================================================
/** A version: MAJOR.MINOR.PATCH, an optional pre-release part after a hyphen
    (0.4.0-test.1, 0.4.0-beta.2) and optional build metadata after a plus; a
    leading v is allowed (the release tags are v0.4.0). */
struct Version
{
    int major = 0, minor = 0, patch = 0;
    juce::StringArray pre; // the pre-release part's dot-separated identifiers; empty for a release
};

/** `text` as a version, or nothing if it isn't one. */
std::optional<Version> parseVersion (const juce::String& text);

/** Negative, 0 or positive as `a` is older than, the same as or newer than `b`, by
    Semantic Versioning's precedence: a pre-release comes before its release
    (0.4.0-test.1 < 0.4.0), its identifiers compare one by one (numbers as numbers,
    below words), and build metadata doesn't count. Something that isn't a version is
    older than any version. */
int compareVersions (const juce::String& a, const juce::String& b);

/** True if `version` has a pre-release part (0.4.0-beta.1). */
bool isPreRelease (const juce::String& version);

//==============================================================================
/** A file of a release. */
struct Asset
{
    juce::String name, url;
    juce::int64 size = 0;
};

/** A release from the release list. */
struct Release
{
    juce::String version; // the tag without its v
    juce::String tag, title, pageUrl, notes;
    bool draft = false, prerelease = false;
    std::vector<Asset> assets;

    const Asset* findAsset (const juce::String& name) const;
    const Asset* findAssetEndingWith (const juce::String& suffix) const;
    /** Its Windows installer, if it has one. */
    const Asset* installer() const { return findAssetEndingWith (kInstallerSuffix); }

    /** As kept in the settings (prefs::found), and back. */
    juce::var toVar() const;
    static std::optional<Release> fromVar (const juce::var&);
};

/** The releases in a release list (the JSON the release API answers: an array of
    releases, or one release). A release whose tag isn't a version is left out. */
std::vector<Release> parseReleases (const juce::String& json);

/** The newest release newer than `current`: never a draft, a pre-release only if
    `preReleases`. Nothing if `current` is the newest. */
std::optional<Release> newestUpdate (const std::vector<Release>& releases, const juce::String& current, bool preReleases);

/** A SHA256SUMS file (`sha256sum`'s lines: the hash, two spaces or a space and a *,
    the file's name) as name -> hash in lower case. Lines that aren't one are skipped. */
std::map<juce::String, juce::String> parseChecksums (const juce::String& text);

/** The SHA-256 of a file's bytes, in lower-case hex (empty if it can't be read). */
juce::String sha256Of (const juce::File&);

/** Release notes (Markdown) as the start-up notice's markup (ui/WingPopups.h: "## "
    headings, "- " bullets): headings of any level become "## ", "* " bullets "- ",
    links their text; emphasis, code marks, tables and HTML comments go. */
juce::String notesAsNotice (const juce::String& markdown);

/** True if a start-up check is due: checks are on, and the last one that got an answer
    was at least 20 hours ago (about once a day, also when Sidecar starts a little
    earlier each day), or is in the future (a clock put back). */
bool isCheckDue (bool checksOn, juce::Time lastCheck, juce::Time now);

/** What this copy of Sidecar can do with an update. */
enum class Mode
{
    Install, // a Windows copy the installer put there (its uninstaller beside it): download, check, run the installer
    OpenPage // the portable zip, macOS, Linux, the Raspberry Pi, Android: the release page in the browser
};
Mode mode();

//==============================================================================
/** Checks for updates and downloads them, in a thread of its own; it tells its
    listeners (on the message thread) whenever its stage or progress changes. */
class Updater final : public juce::ChangeBroadcaster, private juce::AsyncUpdater
{
public:
    enum class Stage
    {
        Idle,        // no check yet this run
        Checking,
        UpToDate,    // the last check found nothing newer
        Available,   // the last check (or an earlier run's) found getFound()
        Failed,      // the last check or download failed (getError())
        Downloading, // getProgress()
        Ready        // the installer is downloaded and its checksum matches: startInstaller()
    };

    Updater (juce::PropertiesFile&, EventLog&, juce::String current = currentVersion());
    ~Updater() override;

    /** Checks now (CHECK FOR UPDATES), unless a check or download is under way. */
    void checkNow();
    /** At start-up: checks if isCheckDue(); returns true if it started a check. */
    bool checkIfDue();

    /** Downloads getFound()'s installer and checks it (Mode::Install only). */
    void download();
    /** Stops a check or download under way. */
    void cancel();
    /** Runs the downloaded installer (Stage::Ready); the caller then quits Sidecar.
        False if it couldn't be started. */
    bool startInstaller();

    /** The newest release newer than this version that a check found (this run or an
        earlier one), if there is one: a pre-release only with OFFER PRE-RELEASES on (a check
        keeps both, so turning it on or off needs no new check). */
    std::optional<Release> getFound() const;
    /** getFound(), unless SKIP THIS VERSION turned it down: what start-up offers. */
    std::optional<Release> startupOffer() const;
    /** SKIP THIS VERSION: `version` isn't offered at start-up (a newer one is); empty clears it. */
    void skip (const juce::String& version);

    Stage getStage() const;
    juce::String getError() const;
    /** The download's progress, 0 to 1 (negative while its size is unknown). */
    float getProgress() const;
    /** When the last check that got an answer was (any run); a null time if never. */
    juce::Time getLastCheck() const;
    const juce::String& getCurrentVersion() const noexcept { return current; }
    juce::PropertiesFile& getSettings() noexcept { return settings; }

    /** The UPDATES pages' status line, e.g. "SIDECAR 0.4.1 IS AVAILABLE" or
        "UP TO DATE (CHECKED 2026-12-05 14:02)". */
    juce::String describe() const;

private:
    class Worker;
    struct Result;

    /** Runs `job` in the worker thread unless one is running; false if one is. */
    bool run (Stage stage, std::function<void()> job);
    /** The worker's text download of `url` (the release list with `api`, the checksums). */
    juce::String fetchText (const juce::String& url, bool api, juce::String& error);
    /** The worker's download of `url` to `file`; `expectedSize` (0: unknown) for the progress. */
    bool fetchFile (const juce::String& url, const juce::File& file, juce::int64 expectedSize, juce::String& error);
    void checkJob();
    void downloadJob (Release);
    void finish (Result);
    void handleAsyncUpdate() override;
    void setProgress (float);

    juce::PropertiesFile& settings;
    EventLog& log;
    const juce::String current;

    mutable juce::CriticalSection lock;
    Stage stage = Stage::Idle;
    juce::String error;
    float progress = -1.0f;
    juce::File installerFile;
    std::vector<Result> results; // from the worker, for the message thread

    std::unique_ptr<Worker> worker;
    /** What the worker is reading from, so cancel() can stop it. */
    juce::WebInputStream* openStream = nullptr;
    juce::ChildProcess* openProcess = nullptr;
    std::atomic<bool> cancelled { false };

    JUCE_DECLARE_WEAK_REFERENCEABLE (Updater)
    JUCE_DECLARE_NON_COPYABLE (Updater)
};

} // namespace livedaw::updates
