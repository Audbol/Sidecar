#include "engine/Updater.h"

#include <juce_cryptography/juce_cryptography.h>

#include <regex>
#include <string>

namespace livedaw::updates
{

juce::String currentVersion()
{
    return JUCE_APPLICATION_VERSION_STRING;
}

//==============================================================================
namespace
{
    /** `text` split at every `separator`, empty parts kept ("1..2" is three parts). */
    juce::StringArray split (const juce::String& text, juce::juce_wchar separator)
    {
        juce::StringArray parts;
        int start = 0;
        for (int i = 0;; ++i)
        {
            if (i == text.length() || text[i] == separator)
            {
                parts.add (text.substring (start, i));
                start = i + 1;
            }
            if (i == text.length())
                break;
        }
        return parts;
    }

    bool isDigits (const juce::String& s)
    {
        return s.isNotEmpty() && s.containsOnly ("0123456789");
    }

    /** A pre-release or build identifier: letters, digits and hyphens, not empty. */
    bool isIdentifier (const juce::String& s)
    {
        return s.isNotEmpty() && s.containsOnly ("0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz-");
    }

    /** Two pre-release identifiers by SemVer's rules: numbers as numbers (any length),
        below words; words by their characters. */
    int compareIdentifiers (const juce::String& a, const juce::String& b)
    {
        const bool numA = isDigits (a), numB = isDigits (b);
        if (numA && numB)
        {
            const auto x = a.trimCharactersAtStart ("0"), y = b.trimCharactersAtStart ("0");
            if (x.length() != y.length())
                return x.length() < y.length() ? -1 : 1;
            return x.compare (y);
        }
        if (numA != numB)
            return numA ? -1 : 1;
        return a.compare (b);
    }

    int sign (int v) { return v < 0 ? -1 : (v > 0 ? 1 : 0); }

    /** A tag (v0.4.0) as a version string (0.4.0). */
    juce::String versionOfTag (const juce::String& tag)
    {
        const auto t = tag.trim();
        return t.startsWithIgnoreCase ("v") ? t.substring (1) : t;
    }

    std::optional<Release> releaseFrom (const juce::var& v)
    {
        if (! v.isObject())
            return {};
        Release r;
        r.tag = v.getProperty ("tag_name", {}).toString();
        r.version = versionOfTag (r.tag);
        if (! parseVersion (r.version))
            return {};
        r.title = v.getProperty ("name", {}).toString();
        r.pageUrl = v.getProperty ("html_url", {}).toString();
        r.notes = v.getProperty ("body", {}).toString();
        r.draft = (bool) v.getProperty ("draft", false);
        r.prerelease = (bool) v.getProperty ("prerelease", false);
        if (const auto* assets = v.getProperty ("assets", {}).getArray())
            for (const auto& a : *assets)
            {
                Asset asset;
                asset.name = a.getProperty ("name", {}).toString();
                asset.url = a.getProperty ("browser_download_url", {}).toString();
                asset.size = (juce::int64) a.getProperty ("size", 0);
                if (asset.name.isNotEmpty() && asset.url.isNotEmpty())
                    r.assets.push_back (asset);
            }
        return r;
    }

    /** What a release list that isn't one says (the server's "message"), for the error. */
    juce::String serverMessage (const juce::String& json)
    {
        const auto v = juce::JSON::parse (json);
        return v.isObject() ? v.getProperty ("message", {}).toString() : juce::String();
    }
} // namespace

std::optional<Version> parseVersion (const juce::String& text)
{
    auto s = text.trim();
    if (s.startsWithIgnoreCase ("v"))
        s = s.substring (1);
    if (const int plus = s.indexOfChar ('+'); plus >= 0)
    {
        for (const auto& id : split (s.substring (plus + 1), '.'))
            if (! isIdentifier (id))
                return {};
        s = s.substring (0, plus);
    }
    Version v;
    if (const int dash = s.indexOfChar ('-'); dash >= 0)
    {
        v.pre = split (s.substring (dash + 1), '.');
        for (const auto& id : v.pre)
            if (! isIdentifier (id))
                return {};
        s = s.substring (0, dash);
    }
    const auto core = split (s, '.');
    if (core.size() != 3)
        return {};
    for (const auto& n : core)
        if (! isDigits (n) || n.length() > 9)
            return {};
    v.major = core[0].getIntValue();
    v.minor = core[1].getIntValue();
    v.patch = core[2].getIntValue();
    return v;
}

int compareVersions (const juce::String& a, const juce::String& b)
{
    const auto x = parseVersion (a), y = parseVersion (b);
    if (! x || ! y)
        return x ? 1 : (y ? -1 : 0);
    for (auto [p, q] : { std::pair { x->major, y->major }, std::pair { x->minor, y->minor }, std::pair { x->patch, y->patch } })
        if (p != q)
            return p < q ? -1 : 1;
    // A release is newer than its pre-releases.
    if (x->pre.isEmpty() || y->pre.isEmpty())
        return x->pre.isEmpty() == y->pre.isEmpty() ? 0 : (x->pre.isEmpty() ? 1 : -1);
    for (int i = 0; i < juce::jmin (x->pre.size(), y->pre.size()); ++i)
        if (const int c = compareIdentifiers (x->pre[i], y->pre[i]); c != 0)
            return sign (c);
    return x->pre.size() == y->pre.size() ? 0 : (x->pre.size() < y->pre.size() ? -1 : 1);
}

bool isPreRelease (const juce::String& version)
{
    const auto v = parseVersion (version);
    return v && ! v->pre.isEmpty();
}

//==============================================================================
const Asset* Release::findAsset (const juce::String& name) const
{
    for (const auto& a : assets)
        if (a.name == name)
            return &a;
    return nullptr;
}

const Asset* Release::findAssetEndingWith (const juce::String& suffix) const
{
    for (const auto& a : assets)
        if (a.name.endsWith (suffix))
            return &a;
    return nullptr;
}

juce::var Release::toVar() const
{
    // The release list's own names, so fromVar reads both.
    auto* o = new juce::DynamicObject();
    o->setProperty ("tag_name", tag.isNotEmpty() ? tag : "v" + version);
    o->setProperty ("name", title);
    o->setProperty ("html_url", pageUrl);
    o->setProperty ("body", notes);
    o->setProperty ("draft", draft);
    o->setProperty ("prerelease", prerelease);
    juce::Array<juce::var> list;
    for (const auto& a : assets)
    {
        auto* asset = new juce::DynamicObject();
        asset->setProperty ("name", a.name);
        asset->setProperty ("browser_download_url", a.url);
        asset->setProperty ("size", a.size);
        list.add (juce::var (asset));
    }
    o->setProperty ("assets", list);
    return juce::var (o);
}

std::optional<Release> Release::fromVar (const juce::var& v)
{
    return releaseFrom (v);
}

std::vector<Release> parseReleases (const juce::String& json)
{
    std::vector<Release> releases;
    const auto v = juce::JSON::parse (json);
    if (const auto* list = v.getArray())
    {
        for (const auto& item : *list)
            if (auto r = releaseFrom (item))
                releases.push_back (std::move (*r));
    }
    else if (auto r = releaseFrom (v))
    {
        releases.push_back (std::move (*r));
    }
    return releases;
}

std::optional<Release> newestUpdate (const std::vector<Release>& releases, const juce::String& current, bool preReleases)
{
    const Release* best = nullptr;
    for (const auto& r : releases)
    {
        if (r.draft || ((r.prerelease || isPreRelease (r.version)) && ! preReleases))
            continue;
        if (compareVersions (r.version, current) > 0 && (best == nullptr || compareVersions (r.version, best->version) > 0))
            best = &r;
    }
    if (best == nullptr)
        return {};
    return *best;
}

std::map<juce::String, juce::String> parseChecksums (const juce::String& text)
{
    std::map<juce::String, juce::String> sums;
    for (auto line : juce::StringArray::fromLines (text))
    {
        line = line.trimEnd();
        if (line.startsWithChar ((juce::juce_wchar) 0xfeff)) // a byte-order mark
            line = line.substring (1);
        if (line.length() < 66)
            continue;
        const auto hash = line.substring (0, 64);
        if (! hash.containsOnly ("0123456789abcdefABCDEF") || line[64] != ' ')
            continue;
        // "<hash>  <name>" (text mode) or "<hash> *<name>" (binary mode).
        auto name = line.substring (65);
        if (name.startsWithChar (' ') || name.startsWithChar ('*'))
            name = name.substring (1);
        if (name.isNotEmpty())
            sums[name] = hash.toLowerCase();
    }
    return sums;
}

juce::String sha256Of (const juce::File& file)
{
    juce::FileInputStream in (file);
    if (! in.openedOk())
        return {};
    return juce::SHA256 (in).toHexString().toLowerCase();
}

juce::String notesAsNotice (const juce::String& markdown)
{
    static const std::regex heading (R"(^#{1,6}\s+)");
    static const std::regex bullet (R"(^\s*[*+-]\s+)");
    static const std::regex link (R"(!?\[([^\]]*)\]\([^)]*\))");
    static const std::regex marks (R"(\*\*|__|`)");

    juce::StringArray out;
    bool inComment = false;
    for (auto line : juce::StringArray::fromLines (markdown))
    {
        line = line.trimEnd();
        const bool hadText = line.trim().isNotEmpty();
        if (inComment)
        {
            if (line.contains ("-->"))
            {
                inComment = false;
                line = line.fromFirstOccurrenceOf ("-->", false, false);
            }
            else
            {
                continue;
            }
        }
        while (line.contains ("<!--"))
        {
            const auto before = line.upToFirstOccurrenceOf ("<!--", false, false);
            if (! line.fromFirstOccurrenceOf ("<!--", false, false).contains ("-->"))
            {
                inComment = true;
                line = before;
                break;
            }
            line = before + line.fromFirstOccurrenceOf ("-->", false, false);
        }
        // A line that was only a comment, or a table (the downloads), goes.
        if ((hadText && line.trim().isEmpty()) || line.trimStart().startsWithChar ('|'))
            continue;

        auto s = line.toStdString();
        if (std::regex_search (s, heading))
            s = "## " + std::regex_replace (s, heading, "", std::regex_constants::format_first_only);
        else if (std::regex_search (s, bullet))
            s = "- " + std::regex_replace (s, bullet, "", std::regex_constants::format_first_only);
        s = std::regex_replace (s, link, "$1");
        s = std::regex_replace (s, marks, "");
        const auto converted = juce::String (juce::CharPointer_UTF8 (s.c_str())).trimEnd();
        // One empty line between paragraphs at most.
        if (converted.isEmpty() && (out.isEmpty() || out[out.size() - 1].isEmpty()))
            continue;
        out.add (converted);
    }
    while (! out.isEmpty() && out[out.size() - 1].isEmpty())
        out.remove (out.size() - 1);
    return out.joinIntoString ("\n");
}

bool isCheckDue (bool checksOn, juce::Time lastCheck, juce::Time now)
{
    if (! checksOn)
        return false;
    if (lastCheck.toMilliseconds() == 0)
        return true;
    const auto since = now - lastCheck;
    return since.inHours() >= 20.0 || since.inMilliseconds() < 0;
}

Mode mode()
{
#if JUCE_WINDOWS
    // The installer puts its uninstaller (unins000.exe) beside Sidecar.exe; the portable zip has none.
    const auto exe = juce::File::getSpecialLocation (juce::File::currentExecutableFile);
    if (! exe.getParentDirectory().findChildFiles (juce::File::findFiles, false, "unins*.exe").isEmpty())
        return Mode::Install;
#endif
    return Mode::OpenPage;
}

//==============================================================================
class Updater::Worker final : public juce::Thread
{
public:
    explicit Worker (std::function<void()> j) : juce::Thread ("Sidecar updater"), job (std::move (j)) {}
    void run() override { job(); }

private:
    std::function<void()> job;
};

struct Updater::Result
{
    enum class Kind
    {
        Checked,
        CheckFailed,
        Downloaded,
        DownloadFailed,
        Cancelled
    };
    Kind kind = Kind::Cancelled;
    std::optional<Release> found, foundPre;
    juce::String error;
    juce::File file;
};

Updater::Updater (juce::PropertiesFile& s, EventLog& l, juce::String currentToUse)
    : settings (s), log (l), current (std::move (currentToUse))
{
    if (getFound())
        stage = Stage::Available;
}

Updater::~Updater()
{
    cancel();
    if (worker != nullptr)
        worker->stopThread (10000);
    cancelPendingUpdate();
}

bool Updater::run (Stage newStage, std::function<void()> job)
{
    if (worker != nullptr && worker->isThreadRunning())
        return false;
    worker.reset();
    cancelled = false;
    {
        const juce::ScopedLock sl (lock);
        stage = newStage;
        error.clear();
        progress = -1.0f;
    }
    sendChangeMessage();
    worker = std::make_unique<Worker> (std::move (job));
    worker->startThread (juce::Thread::Priority::low);
    return true;
}

void Updater::checkNow()
{
    run (Stage::Checking, [this] { checkJob(); });
}

bool Updater::checkIfDue()
{
    const auto last = juce::Time (settings.getValue (prefs::lastCheck).getLargeIntValue());
    if (! isCheckDue (settings.getBoolValue (prefs::checkAtStartup, true), last, juce::Time::getCurrentTime()))
        return false;
    return run (Stage::Checking, [this] { checkJob(); });
}

void Updater::download()
{
    const auto found = getFound();
    if (! found)
        return;
    run (Stage::Downloading, [this, release = *found] { downloadJob (release); });
}

void Updater::cancel()
{
    cancelled = true;
    const juce::ScopedLock sl (lock);
    if (openStream != nullptr)
        openStream->cancel();
    if (openProcess != nullptr)
        openProcess->kill();
}

bool Updater::startInstaller()
{
    juce::File file;
    {
        const juce::ScopedLock sl (lock);
        if (stage != Stage::Ready)
            return false;
        file = installerFile;
    }
#if JUCE_WINDOWS
    // /SP-: no "This will install... continue?" question first. The installer keeps the
    // folder and the per-user or all-users choice of the copy it updates.
    if (file.existsAsFile() && file.startAsProcess ("/SP-"))
    {
        log.info ("Update: started the installer " + file.getFileName() + "; Sidecar quits");
        return true;
    }
    log.warning ("Update: could not start the installer " + file.getFullPathName());
#else
    juce::ignoreUnused (file);
#endif
    return false;
}

std::optional<Release> Updater::getFound() const
{
    const bool pre = settings.getBoolValue (prefs::preReleases, false);
    for (const auto* key : { pre ? prefs::foundPre : prefs::found, prefs::found })
        if (auto r = Release::fromVar (juce::JSON::parse (settings.getValue (key))))
            if (compareVersions (r->version, current) > 0 && (pre || ! (r->prerelease || isPreRelease (r->version))))
                return r;
    return {};
}

std::optional<Release> Updater::startupOffer() const
{
    auto r = getFound();
    if (r && r->version == settings.getValue (prefs::skipped))
        return {};
    return r;
}

void Updater::skip (const juce::String& version)
{
    if (version.isEmpty())
        settings.removeValue (prefs::skipped);
    else
        settings.setValue (prefs::skipped, version);
    settings.saveIfNeeded();
}

Updater::Stage Updater::getStage() const
{
    const juce::ScopedLock sl (lock);
    return stage;
}

juce::String Updater::getError() const
{
    const juce::ScopedLock sl (lock);
    return error;
}

float Updater::getProgress() const
{
    const juce::ScopedLock sl (lock);
    return progress;
}

juce::Time Updater::getLastCheck() const
{
    return juce::Time (settings.getValue (prefs::lastCheck).getLargeIntValue());
}

juce::String Updater::describe() const
{
    const auto found = getFound();
    const auto name = found ? "SIDECAR " + found->version : juce::String();
    switch (getStage())
    {
        case Stage::Checking:
            return "CHECKING FOR UPDATES...";
        case Stage::Downloading:
        {
            const float p = getProgress();
            return "DOWNLOADING " + name + (p >= 0.0f ? ": " + juce::String (juce::roundToInt (p * 100.0f)) + " %" : juce::String ("..."));
        }
        case Stage::Ready:
            return name + " IS DOWNLOADED AND ITS CHECKSUM MATCHES: READY TO INSTALL";
        case Stage::Failed:
            return getError().toUpperCase();
        case Stage::Idle:
        case Stage::UpToDate:
        case Stage::Available:
            break;
    }
    if (found)
        return name + (found->prerelease || isPreRelease (found->version) ? " (A PRE-RELEASE)" : juce::String()) + " IS AVAILABLE";
    const auto last = getLastCheck();
    if (last.toMilliseconds() == 0)
        return "NOT CHECKED YET";
    return (getStage() == Stage::UpToDate ? "UP TO DATE (CHECKED " : "LAST CHECKED ") + last.formatted ("%Y-%m-%d %H:%M") + (getStage() == Stage::UpToDate ? ")" : "");
}

//==============================================================================
namespace
{
    /** Keeps `slot` pointing at what the worker reads from while it does (cancel() stops it). */
    template <typename T>
    struct Tracked
    {
        Tracked (juce::CriticalSection& l, T*& s, T* value) : lock (l), slot (s)
        {
            const juce::ScopedLock sl (lock);
            slot = value;
        }
        ~Tracked()
        {
            const juce::ScopedLock sl (lock);
            slot = nullptr;
        }
        juce::CriticalSection& lock;
        T*& slot;
    };

    constexpr int kTimeoutMs = 15000;
    constexpr juce::int64 kMaxText = 4 * 1024 * 1024, kMaxFile = 1024 * 1024 * 1024;
} // namespace

juce::String Updater::fetchText (const juce::String& url, bool api, juce::String& err)
{
#if JUCE_LINUX || JUCE_BSD
    // JUCE's own web streams speak plain HTTP here: the system's curl reaches HTTPS
    // (it comes with Raspberry Pi OS and most desktops).
    juce::ChildProcess process;
    juce::StringArray args { "curl", "-fsSL", "--proto", "=https", "--max-time", "30", "-A", "Sidecar-updater" };
    if (api)
    {
        args.add ("-H");
        args.add ("Accept: application/vnd.github+json");
    }
    args.add (url);
    if (! process.start (args, juce::ChildProcess::wantStdOut))
    {
        err = "Could not check for updates: curl isn't installed";
        return {};
    }
    juce::String text;
    {
        const Tracked<juce::ChildProcess> tracked (lock, openProcess, &process);
        if (! cancelled)
            text = process.readAllProcessOutput();
    }
    process.waitForProcessToFinish (kTimeoutMs);
    if (cancelled)
        return {};
    if (const auto code = process.getExitCode(); code != 0)
    {
        err = "Could not reach the release page (curl's exit code " + juce::String ((int) code) + ")";
        return {};
    }
    if (text.isEmpty())
        err = "The release page answered nothing";
    return text;
#else
    juce::WebInputStream stream (juce::URL (url), false);
    stream.withConnectionTimeout (kTimeoutMs).withNumRedirectsToFollow (5);
    if (api)
        stream.withExtraHeaders ("Accept: application/vnd.github+json");
    const Tracked<juce::WebInputStream> tracked (lock, openStream, &stream);
    if (cancelled || ! stream.connect (nullptr))
    {
        err = "Could not reach the release page (no connection?)";
        return {};
    }
    if (const int status = stream.getStatusCode(); status != 200)
    {
        err = "The release page answered " + juce::String (status);
        return {};
    }
    juce::MemoryOutputStream out;
    char buffer[16384];
    while (! cancelled && ! stream.isExhausted() && out.getDataSize() < (size_t) kMaxText)
    {
        const int n = stream.read (buffer, (int) sizeof (buffer));
        if (n <= 0)
            break;
        out.write (buffer, (size_t) n);
    }
    if (cancelled)
        return {};
    if (out.getDataSize() == 0)
        err = "The release page answered nothing";
    return out.toUTF8();
#endif
}

bool Updater::fetchFile (const juce::String& url, const juce::File& file, juce::int64 expectedSize, juce::String& err)
{
    file.deleteFile();
    juce::WebInputStream stream (juce::URL (url), false);
    stream.withConnectionTimeout (kTimeoutMs).withNumRedirectsToFollow (5);
    const Tracked<juce::WebInputStream> tracked (lock, openStream, &stream);
    if (cancelled || ! stream.connect (nullptr))
    {
        err = "Could not download the update (no connection?)";
        return false;
    }
    if (const int status = stream.getStatusCode(); status != 200)
    {
        err = "The download answered " + juce::String (status);
        return false;
    }
    const auto total = expectedSize > 0 ? expectedSize : stream.getTotalLength();
    bool written = false;
    {
        juce::FileOutputStream out (file);
        if (! out.openedOk())
        {
            err = "Could not write " + file.getFullPathName();
            return false;
        }
        juce::HeapBlock<char> buffer (65536);
        juce::int64 done = 0;
        float shown = -1.0f;
        while (! cancelled && ! stream.isExhausted() && done < kMaxFile)
        {
            const int n = stream.read (buffer, 65536);
            if (n <= 0)
                break;
            if (! out.write (buffer, (size_t) n))
            {
                err = "Could not write " + file.getFullPathName() + " (disk full?)";
                break;
            }
            done += n;
            if (total > 0)
                if (const float p = (float) juce::jmin (1.0, (double) done / (double) total); p - shown >= 0.01f)
                    setProgress (shown = p);
        }
        out.flush();
        written = err.isEmpty() && ! cancelled && ! out.getStatus().failed();
    }
    if (! written)
        file.deleteFile();
    return written;
}

void Updater::setProgress (float p)
{
    {
        const juce::ScopedLock sl (lock);
        progress = p;
    }
    sendChangeMessage(); // (any thread: it calls its listeners on the message thread)
}

void Updater::checkJob()
{
    Result result;
    juce::String err;
    const auto text = fetchText (kReleasesApi, true, err);
    if (cancelled)
        return finish (result);
    const auto releases = parseReleases (text);
    if (releases.empty())
    {
        result.kind = Result::Kind::CheckFailed;
        const auto message = serverMessage (text);
        result.error = err.isNotEmpty() ? err : "The release list couldn't be read" + (message.isNotEmpty() ? " (" + message + ")" : juce::String());
        return finish (result);
    }
    result.kind = Result::Kind::Checked;
    result.found = newestUpdate (releases, current, false);
    result.foundPre = newestUpdate (releases, current, true);
    finish (result);
}

void Updater::downloadJob (Release release)
{
    Result result;
    result.kind = Result::Kind::DownloadFailed;
    const auto* installer = release.installer();
    const auto* sums = release.findAsset (kChecksumsAsset);
    if (installer == nullptr)
    {
        result.error = "Sidecar " + release.version + " has no Windows installer";
        return finish (result);
    }
    if (sums == nullptr)
    {
        result.error = "Sidecar " + release.version + " has no " + kChecksumsAsset + ", so its installer can't be checked: not installed";
        return finish (result);
    }

    const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("Sidecar-update");
    dir.deleteRecursively();
    if (! dir.createDirectory())
    {
        result.error = "Could not make the download folder " + dir.getFullPathName();
        return finish (result);
    }

    juce::String err;
    const auto expected = parseChecksums (fetchText (sums->url, false, err));
    if (cancelled)
        return finish ({});
    const auto it = expected.find (installer->name);
    if (it == expected.end())
    {
        result.error = err.isNotEmpty() ? "Could not read the release's " + juce::String (kChecksumsAsset) + ": " + err
                                        : juce::String (kChecksumsAsset) + " doesn't list " + installer->name + ": not installed";
        return finish (result);
    }

    const auto file = dir.getChildFile (juce::File::createLegalFileName (installer->name));
    if (! fetchFile (installer->url, file, installer->size, err))
    {
        if (cancelled)
            return finish ({});
        result.error = err;
        return finish (result);
    }
    if ((installer->size > 0 && file.getSize() != installer->size) || sha256Of (file) != it->second)
    {
        file.deleteFile();
        result.error = "The download doesn't match its SHA-256 checksum, so it was deleted: not installed";
        return finish (result);
    }
    result.kind = Result::Kind::Downloaded;
    result.file = file;
    finish (result);
}

void Updater::finish (Result result)
{
    {
        const juce::ScopedLock sl (lock);
        results.push_back (std::move (result));
    }
    triggerAsyncUpdate();
}

void Updater::handleAsyncUpdate()
{
    std::vector<Result> done;
    {
        const juce::ScopedLock sl (lock);
        done.swap (results);
    }
    for (auto& r : done)
    {
        Stage next = Stage::Idle;
        juce::String message;
        switch (r.kind)
        {
            case Result::Kind::Checked:
                settings.setValue (prefs::lastCheck, juce::String (juce::Time::currentTimeMillis()));
                for (auto [key, release] : { std::pair { prefs::found, &r.found }, std::pair { prefs::foundPre, &r.foundPre } })
                    if (*release)
                        settings.setValue (key, juce::JSON::toString ((*release)->toVar(), true));
                    else
                        settings.removeValue (key);
                settings.saveIfNeeded();
                if (const auto offered = getFound())
                {
                    next = Stage::Available;
                    log.info ("Update check: Sidecar " + offered->version + " is available (this is " + current + ")");
                }
                else
                {
                    next = Stage::UpToDate;
                    log.info ("Update check: Sidecar " + current + " is up to date"
                              + (r.foundPre ? " (pre-release " + r.foundPre->version + " not offered)" : juce::String()));
                }
                break;
            case Result::Kind::CheckFailed:
                next = Stage::Failed;
                message = r.error;
                log.info ("Update check: " + r.error);
                break;
            case Result::Kind::Downloaded:
                next = Stage::Ready;
                log.info ("Update: downloaded " + r.file.getFileName() + "; its SHA-256 checksum matches the release's");
                break;
            case Result::Kind::DownloadFailed:
                next = Stage::Failed;
                message = r.error;
                log.warning ("Update: " + r.error);
                break;
            case Result::Kind::Cancelled:
                next = getFound() ? Stage::Available : Stage::Idle;
                break;
        }
        const juce::ScopedLock sl (lock);
        stage = next;
        error = message;
        installerFile = r.kind == Result::Kind::Downloaded ? r.file : juce::File();
    }
    sendChangeMessage();
}

} // namespace livedaw::updates
