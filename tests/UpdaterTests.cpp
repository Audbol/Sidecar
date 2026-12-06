#include "TestHelpers.h"
#include "engine/EventLog.h"
#include "engine/Updater.h"

#include <juce_core/juce_core.h>

using namespace livedaw;
using namespace livedaw::updates;

namespace
{
/** A release list as the release API answers it, cut down to the fields the updater
    reads, out of order: a pre-release, a release, a draft (a test build), a tag that
    isn't a version, an older release, and a release candidate not marked as a pre-release. */
const char* const kReleaseList = R"JSON([
  {
    "tag_name": "v0.5.0-beta.1",
    "name": "Sidecar v0.5.0-beta.1",
    "html_url": "https://github.com/Audbol/Sidecar/releases/tag/v0.5.0-beta.1",
    "draft": false,
    "prerelease": true,
    "body": "Beta notes",
    "assets": [
      { "name": "Sidecar-0.5.0-beta.1-Windows-x64-Setup.exe", "size": 1234, "browser_download_url": "https://example.invalid/b/setup.exe" },
      { "name": "SHA256SUMS.txt", "size": 99, "browser_download_url": "https://example.invalid/b/SHA256SUMS.txt" }
    ]
  },
  {
    "tag_name": "v0.4.1",
    "name": "Sidecar v0.4.1",
    "html_url": "https://github.com/Audbol/Sidecar/releases/tag/v0.4.1",
    "draft": false,
    "prerelease": false,
    "body": "## What's new\n- A fix",
    "assets": [
      { "name": "Sidecar-0.4.1-Linux-aarch64.tar.gz", "size": 500, "browser_download_url": "https://example.invalid/1/pi.tar.gz" },
      { "name": "Sidecar-0.4.1-Windows-x64-Setup.exe", "size": 4321, "browser_download_url": "https://example.invalid/1/setup.exe" },
      { "name": "SHA256SUMS.txt", "size": 88, "browser_download_url": "https://example.invalid/1/SHA256SUMS.txt" },
      { "name": "no-url" }
    ]
  },
  { "tag_name": "v0.4.2-test.1", "draft": true, "prerelease": true, "assets": [] },
  { "tag_name": "nightly", "draft": false, "prerelease": false, "assets": [] },
  { "tag_name": "v0.3.2", "draft": false, "prerelease": false, "assets": [] },
  { "tag_name": "v0.4.1-rc.1", "draft": false, "prerelease": false, "assets": [] }
])JSON";

juce::File scratchFolder()
{
    auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("sidecar-updater-tests-" + juce::String (juce::Time::currentTimeMillis()));
    dir.deleteRecursively();
    dir.createDirectory();
    return dir;
}
} // namespace

class UpdaterTests final : public juce::UnitTest
{
public:
    UpdaterTests() : juce::UnitTest ("Updater", "LiveDAW") {}

    void runTest() override
    {
        versions();
        releases();
        checksums();
        notes();
        checkTiming();
        updater();
    }

private:
    void versions()
    {
        beginTest ("Version parsing");
        {
            const auto v = parseVersion ("v1.2.3-rc.1+build.5");
            expect (v.has_value());
            expectEquals (v->major, 1);
            expectEquals (v->minor, 2);
            expectEquals (v->patch, 3);
            expect (v->pre == juce::StringArray ({ "rc", "1" }));
            expect (parseVersion (" 0.4.0 ").has_value());
            expect (parseVersion ("V0.4.0").has_value());
            for (auto* bad : { "", "0.4", "0.4.0.1", "0.4.x", "0.4.0-", "0.4.0-a..b", "0.4.0+", "0.4.0-beta!", "v", "nightly", "-1.0.0" })
                expect (! parseVersion (bad).has_value(), bad);
            expect (isPreRelease ("0.4.0-test.1"));
            expect (isPreRelease ("v0.5.0-beta.1+abc"));
            expect (! isPreRelease ("0.4.0"));
            expect (! isPreRelease ("0.4.0+abc"));
            expect (! isPreRelease ("junk"));
        }

        beginTest ("Version order");
        {
            expect (compareVersions ("0.3.2", "0.4.0") < 0);
            expect (compareVersions ("0.4.0", "0.3.2") > 0);
            expect (compareVersions ("v0.4.0", "0.4.0") == 0);
            expect (compareVersions ("0.10.0", "0.9.9") > 0);
            expect (compareVersions ("1.0.0", "0.99.99") > 0);
            expect (compareVersions ("0.4.1", "0.4.0") > 0);
            // A test build or pre-release comes before its release.
            expect (compareVersions ("0.4.0-test.1", "0.4.0") < 0);
            expect (compareVersions ("0.4.0", "0.4.0-test.9") > 0);
            expect (compareVersions ("0.4.0-test.2", "0.4.0-test.10") < 0); // numbers as numbers
            expect (compareVersions ("0.4.0-test.10", "0.3.9") > 0);
            // Build metadata doesn't count.
            expect (compareVersions ("0.4.0+abc", "0.4.0+def") == 0);
            // What isn't a version is older than any version.
            expect (compareVersions ("junk", "0.0.1") < 0);
            expect (compareVersions ("0.0.1", "junk") > 0);
            expect (compareVersions ("junk", "other") == 0);

            // Semantic Versioning's own example, in order.
            const juce::StringArray chain { "1.0.0-alpha", "1.0.0-alpha.1", "1.0.0-alpha.beta", "1.0.0-beta",
                                            "1.0.0-beta.2", "1.0.0-beta.11", "1.0.0-rc.1", "1.0.0" };
            for (int i = 0; i < chain.size(); ++i)
                for (int j = 0; j < chain.size(); ++j)
                {
                    const int c = compareVersions (chain[i], chain[j]);
                    expect (i < j ? c < 0 : (i > j ? c > 0 : c == 0), chain[i] + " vs " + chain[j]);
                }
            // Numeric identifiers sort below words, also long numbers.
            expect (compareVersions ("1.0.0-1", "1.0.0-alpha") < 0);
            expect (compareVersions ("1.0.0-99999999999999999999", "1.0.0-100000000000000000000") < 0);
            expect (compareVersions ("1.0.0-007", "1.0.0-7") == 0);
        }
    }

    void releases()
    {
        beginTest ("Release list parsing");
        const auto list = parseReleases (kReleaseList);
        // "nightly" isn't a version.
        expectEquals ((int) list.size(), 5);
        const auto& beta = list[0];
        expectEquals (beta.version, juce::String ("0.5.0-beta.1"));
        expectEquals (beta.tag, juce::String ("v0.5.0-beta.1"));
        expect (beta.prerelease && ! beta.draft);
        expectEquals (beta.notes, juce::String ("Beta notes"));
        const auto& full = list[1];
        expectEquals (full.version, juce::String ("0.4.1"));
        expectEquals (full.title, juce::String ("Sidecar v0.4.1"));
        expectEquals (full.pageUrl, juce::String ("https://github.com/Audbol/Sidecar/releases/tag/v0.4.1"));
        expectEquals ((int) full.assets.size(), 3); // the asset without a URL is left out
        expect (full.installer() != nullptr);
        expectEquals (full.installer()->name, juce::String ("Sidecar-0.4.1-Windows-x64-Setup.exe"));
        expectEquals (full.installer()->url, juce::String ("https://example.invalid/1/setup.exe"));
        expectEquals (full.installer()->size, (juce::int64) 4321);
        expect (full.findAsset (kChecksumsAsset) != nullptr);
        expect (full.findAsset ("Sidecar-0.4.1-macOS.dmg") == nullptr);
        expect (list[2].draft);
        expectEquals (list[4].version, juce::String ("0.4.1-rc.1"));
        expect (list[4].installer() == nullptr);

        // One release (the latest-release answer), and answers that aren't a list.
        expectEquals ((int) parseReleases (R"({ "tag_name": "v0.4.1", "assets": [] })").size(), 1);
        expect (parseReleases ("").empty());
        expect (parseReleases ("<html>not json</html>").empty());
        expect (parseReleases (R"({ "message": "API rate limit exceeded" })").empty());
        expect (parseReleases ("[1, \"two\", null]").empty());

        beginTest ("The newest update");
        {
            const auto offered = newestUpdate (list, "0.4.0", false);
            expect (offered.has_value());
            expectEquals (offered->version, juce::String ("0.4.1"));
            // With pre-releases: the beta; never the draft.
            expectEquals (newestUpdate (list, "0.4.0", true)->version, juce::String ("0.5.0-beta.1"));
            expectEquals (newestUpdate (list, "0.4.1", true)->version, juce::String ("0.5.0-beta.1"));
            // Up to date, or newer than every release.
            expect (! newestUpdate (list, "0.4.1", false).has_value());
            expect (! newestUpdate (list, "0.5.0", true).has_value());
            expect (! newestUpdate (list, "1.0.0", false).has_value());
            // A test build of a version gets that version once it is out.
            expectEquals (newestUpdate (list, "0.4.1-test.2", false)->version, juce::String ("0.4.1"));
            // A release candidate counts as a pre-release even when not marked as one.
            expectEquals (newestUpdate (list, "0.4.1-beta.1", false)->version, juce::String ("0.4.1"));
            expectEquals (newestUpdate (list, "0.4.0", true)->version, juce::String ("0.5.0-beta.1"));
            std::vector<Release> rcOnly { list[4] };
            expect (! newestUpdate (rcOnly, "0.4.0", false).has_value());
            expectEquals (newestUpdate (rcOnly, "0.4.0", true)->version, juce::String ("0.4.1-rc.1"));
            // A draft only: nothing, pre-releases or not.
            std::vector<Release> draftOnly { list[2] };
            expect (! newestUpdate (draftOnly, "0.4.0", true).has_value());
            // The list's order doesn't matter.
            std::vector<Release> reversed (list.rbegin(), list.rend());
            expectEquals (newestUpdate (reversed, "0.3.0", false)->version, juce::String ("0.4.1"));
        }

        beginTest ("A release kept in the settings");
        {
            const auto again = Release::fromVar (juce::JSON::parse (juce::JSON::toString (list[1].toVar(), true)));
            expect (again.has_value());
            expectEquals (again->version, list[1].version);
            expectEquals (again->tag, list[1].tag);
            expectEquals (again->title, list[1].title);
            expectEquals (again->pageUrl, list[1].pageUrl);
            expectEquals (again->notes, list[1].notes);
            expect (again->prerelease == list[1].prerelease && again->draft == list[1].draft);
            expectEquals ((int) again->assets.size(), (int) list[1].assets.size());
            expectEquals (again->installer()->url, list[1].installer()->url);
            expectEquals (again->installer()->size, list[1].installer()->size);
            expect (! Release::fromVar (juce::var()).has_value());
            expect (! Release::fromVar (juce::JSON::parse ("{\"tag_name\": \"latest\"}")).has_value());
        }
    }

    void checksums()
    {
        beginTest ("SHA256SUMS");
        const juce::String abc = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
        const juce::String empty = "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855";
        juce::String text;
        text << juce::String::charToString ((juce::juce_wchar) 0xfeff) << abc << "  Sidecar-0.4.1-Windows-x64-Setup.exe\r\n"
             << empty.toUpperCase() << " *Sidecar-0.4.1-Windows-x64.zip\r\n"
             << "# a comment\n"
             << "\n"
             << "abc123  too-short.txt\n"
             << abc << "\n"                                   // no name
             << abc.replaceCharacter ('a', 'g') << "  not-hex.txt\n"
             << abc << "\tTab-separated.txt\n"
             << empty << "  Sidecar 0.4.1 with spaces.txt\n";
        const auto sums = parseChecksums (text);
        expectEquals ((int) sums.size(), 3);
        expectEquals (sums.at ("Sidecar-0.4.1-Windows-x64-Setup.exe"), abc);
        expectEquals (sums.at ("Sidecar-0.4.1-Windows-x64.zip"), empty); // lower case
        expectEquals (sums.at ("Sidecar 0.4.1 with spaces.txt"), empty);
        expect (sums.count ("too-short.txt") == 0 && sums.count ("not-hex.txt") == 0);

        beginTest ("A file's SHA-256");
        const auto dir = scratchFolder();
        const auto file = dir.getChildFile ("Sidecar-0.4.1-Windows-x64-Setup.exe");
        expect (file.replaceWithText ("abc", false, false, nullptr));
        expectEquals (sha256Of (file), abc);
        // The check the download gets: the file's hash against the release's list.
        expect (sha256Of (file) == sums.at (file.getFileName()));
        expect (file.replaceWithText ("abd", false, false, nullptr));
        expect (sha256Of (file) != sums.at (file.getFileName()));
        const auto none = dir.getChildFile ("empty.bin");
        expect (none.create().wasOk());
        expectEquals (sha256Of (none), empty);
        expect (sha256Of (dir.getChildFile ("missing.bin")).isEmpty());
        // A file bigger than one read: the standard test of a million "a"s.
        const auto big = dir.getChildFile ("big.bin");
        {
            juce::MemoryBlock block (1000000, true);
            block.fillWith (0x61);
            expect (big.replaceWithData (block.getData(), block.getSize()));
        }
        expectEquals (sha256Of (big), juce::String ("cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0"));
        dir.deleteRecursively();
    }

    void notes()
    {
        beginTest ("Release notes as notice text");
        const auto shown = notesAsNotice ("# Sidecar 0.4.1\r\n"
                                          "\r\n"
                                          "### Added\n"
                                          "* A **built-in** updater, see [the guide](https://example.invalid/guide).\n"
                                          "  - nested `code`\n"
                                          "+ plus bullet\n"
                                          "\n\n\n"
                                          "<!-- hidden -->\n"
                                          "Kept <!-- not this --> text\n"
                                          "<!-- a comment\n"
                                          "over lines -->after\n"
                                          "| Platform | File |\n"
                                          "| --- | --- |\n"
                                          "![picture](https://example.invalid/p.png)\n"
                                          "---\n"
                                          "\n");
        expectEquals (shown, juce::String ("## Sidecar 0.4.1\n"
                                           "\n"
                                           "## Added\n"
                                           "- A built-in updater, see the guide.\n"
                                           "- nested code\n"
                                           "- plus bullet\n"
                                           "\n"
                                           "Kept  text\n"
                                           "after\n"
                                           "picture\n"
                                           "---"));
        expect (notesAsNotice ("").isEmpty());
    }

    void checkTiming()
    {
        beginTest ("When a start-up check is due");
        const auto now = juce::Time::getCurrentTime();
        expect (! isCheckDue (false, juce::Time(), now));
        expect (isCheckDue (true, juce::Time(), now));
        expect (! isCheckDue (true, now - juce::RelativeTime::hours (1), now));
        expect (! isCheckDue (true, now - juce::RelativeTime::hours (19.9), now));
        expect (isCheckDue (true, now - juce::RelativeTime::hours (20), now));
        expect (isCheckDue (true, now - juce::RelativeTime::days (3), now));
        expect (isCheckDue (true, now + juce::RelativeTime::hours (5), now)); // the clock was put back
    }

    void updater()
    {
        beginTest ("What the updater offers");
        const auto dir = scratchFolder();
        offers (dir);
        dir.deleteRecursively(); // (after the settings files have saved themselves)
    }

    void offers (const juce::File& dir)
    {
        juce::PropertiesFile settings (dir.getChildFile ("test.settings"), {});
        EventLog log;
        const auto list = parseReleases (kReleaseList);
        settings.setValue (prefs::found, juce::JSON::toString (list[1].toVar(), true));    // 0.4.1
        settings.setValue (prefs::foundPre, juce::JSON::toString (list[0].toVar(), true)); // 0.5.0-beta.1
        // No check: what would start one is off or not due.
        settings.setValue (prefs::checkAtStartup, false);
        {
            Updater u (settings, log, "0.4.0");
            expect (u.getStage() == Updater::Stage::Available);
            expect (! u.checkIfDue());
            expectEquals (u.getFound()->version, juce::String ("0.4.1"));
            expect (u.describe().contains ("SIDECAR 0.4.1 IS AVAILABLE"), u.describe());
            expectEquals (u.startupOffer()->version, juce::String ("0.4.1"));
            // SKIP THIS VERSION.
            u.skip ("0.4.1");
            expect (! u.startupOffer().has_value());
            expect (u.getFound().has_value()); // (SETUP's UPDATES still shows it)
            // OFFER PRE-RELEASES: the beta, which isn't skipped.
            settings.setValue (prefs::preReleases, true);
            expectEquals (u.getFound()->version, juce::String ("0.5.0-beta.1"));
            expectEquals (u.startupOffer()->version, juce::String ("0.5.0-beta.1"));
            expect (u.describe().contains ("PRE-RELEASE"), u.describe());
            settings.setValue (prefs::preReleases, false);
            u.skip ({});
            expectEquals (u.startupOffer()->version, juce::String ("0.4.1"));
            // Not ready to install: nothing downloaded.
            expect (! u.startInstaller());
        }
        {
            // Once 0.4.1 is installed, what was found is nothing new.
            Updater u (settings, log, "0.4.1");
            expect (u.getStage() == Updater::Stage::Idle);
            expect (! u.getFound().has_value());
            expect (! u.startupOffer().has_value());
            settings.setValue (prefs::preReleases, true);
            expectEquals (u.getFound()->version, juce::String ("0.5.0-beta.1"));
            settings.setValue (prefs::preReleases, false);
        }
        {
            // Checked a moment ago: not due, even with checks on.
            settings.setValue (prefs::checkAtStartup, true);
            settings.setValue (prefs::lastCheck, juce::String (juce::Time::currentTimeMillis()));
            Updater u (settings, log, "0.4.0");
            expect (! u.checkIfDue());
            expect (u.getStage() == Updater::Stage::Available);
            expect (u.describe().contains ("0.4.1"));
        }
        {
            // Nothing found yet.
            juce::PropertiesFile fresh (dir.getChildFile ("fresh.settings"), {});
            fresh.setValue (prefs::checkAtStartup, false);
            Updater u (fresh, log, "0.4.0");
            expect (u.getStage() == Updater::Stage::Idle);
            expectEquals (u.describe(), juce::String ("NOT CHECKED YET"));
            expect (! u.startupOffer().has_value());
        }
    }
};

static UpdaterTests updaterTests;

/** The real release list, by hand only (it needs the network): `LiveDAWTests "Updater
    (network)"`. As Sidecar 0.3.1 it must find a newer release with a Windows installer and
    a SHA256SUMS.txt. With SIDECAR_UPDATER_DOWNLOAD=1 it also downloads that installer and
    checks it against the release's checksums, as INSTALL does (it never runs it). */
class UpdaterNetworkTests final : public juce::UnitTest
{
public:
    UpdaterNetworkTests() : juce::UnitTest ("Updater (network)", "Network") {}

    void runTest() override
    {
        beginTest ("The release list");
        const auto dir = scratchFolder();
        {
            juce::PropertiesFile settings (dir.getChildFile ("test.settings"), {});
            EventLog log;
            Updater u (settings, log, "0.3.1");
            u.checkNow();
            for (int i = 0; i < 600 && u.getStage() == Updater::Stage::Checking; ++i)
                test::pumpMessages (50);
            expect (u.getStage() == Updater::Stage::Available, u.describe());
            const auto found = u.getFound();
            expect (found.has_value());
            if (! found)
                return;
            logMessage ("Found " + found->version + ": " + found->pageUrl);
            expect (compareVersions (found->version, "0.3.2") >= 0);
            expect (found->installer() != nullptr);
            expect (found->findAsset (kChecksumsAsset) != nullptr);

            if (juce::SystemStats::getEnvironmentVariable ("SIDECAR_UPDATER_DOWNLOAD", {}) == "1")
            {
                beginTest ("The installer's download and its checksum");
                u.download();
                for (int i = 0; i < 12000 && u.getStage() == Updater::Stage::Downloading; ++i)
                    test::pumpMessages (50);
                expect (u.getStage() == Updater::Stage::Ready, u.describe());
                logMessage (u.describe());
            }
        }
        dir.deleteRecursively();
    }
};

static UpdaterNetworkTests updaterNetworkTests;
