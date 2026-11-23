// VoxDeck.exe --selftest update <log>        offline: versions, GitHub release JSON, download checks
// VoxDeck.exe --selftest update-live <log>   also asks GitHub for the real latest release (one GET, no download)
#include "Updater.h"

using namespace juce;

int runUpdaterSelfTest (bool live, const File& logFile)
{
    StringArray log;
    int fails = 0;
    auto out = [&] (const String& s) { log.add (s); logFile.replaceWithText (log.joinIntoString ("\r\n")); };
    auto check = [&] (bool ok, const String& what) { if (! ok) ++fails; out (String (ok ? "  ok    " : "  FAIL  ") + what); };
    using Updater::Version;

    out ("This build: " + Updater::current().toString() + ", repo: " + (Updater::repo().isEmpty() ? String ("(none)") : Updater::repo()));
    check (Updater::current().isValid(), "this build knows its own version");

    out ("Versions");
    check (Version::parse ("v1.2.10") > Version::parse ("v1.2.9"), "1.2.10 is newer than 1.2.9 (numbers, not text)");
    check (Version::parse ("1.3.0") > Version::parse ("v1.2.99"), "1.3.0 > 1.2.99");
    check (Version::parse ("2.0") > Version::parse ("1.9.9"), "2.0 > 1.9.9");
    check (! (Version::parse ("1.2.0") > Version::parse ("1.2.0")), "same version is not an update");
    check (! (Version::parse ("1.1.9") > Version::parse ("1.2.0")), "older is not an update");
    check (Version::parse ("v1.2.1-beta").toString() == "1.2.1", "a suffix is ignored");
    check (! Version::parse ("latest").isValid() && ! Version::parse ("1.x.0").isValid() && ! Version::parse ("").isValid(), "junk tags aren't versions");

    out ("GitHub release JSON");
    const String sha = "9f86d081884c7d659a2feaa0c55ad015a3bf4f1b2b0b822cd15d6c15b0f00a08";
    auto json = [&] (const String& tag, const String& assetName, const String& url, bool draft, const String& digest)
    {
        return "{\"tag_name\":\"" + tag + "\",\"name\":\"VoxDeck " + tag + "\",\"draft\":" + (draft ? "true" : "false") + ",\"prerelease\":false,"
               "\"html_url\":\"https://github.com/o/VoxDeck/releases/tag/" + tag + "\",\"body\":\"- fixed the rack\\r\\n- updates\","
               "\"assets\":[{\"name\":\"VoxDeck-source.zip\",\"browser_download_url\":\"https://github.com/o/VoxDeck/releases/download/" + tag + "/x.zip\",\"size\":5},"
               "{\"name\":\"" + assetName + "\",\"browser_download_url\":\"" + url + "\",\"size\":48608768" + (digest.isNotEmpty() ? ",\"digest\":\"" + digest + "\"" : String()) + "}]}";
    };
    const String goodUrl = "https://github.com/o/VoxDeck/releases/download/v1.2.1/VoxDeck-Setup.exe";
    {
        auto r = Updater::parseRelease (json ("v1.2.1", "VoxDeck-Setup.exe", goodUrl, false, "sha256:" + sha.toUpperCase()));
        check (r.ok && r.version.toString() == "1.2.1", "a normal release parses (" + (r.ok ? r.version.toString() : r.error) + ")");
        check (r.assetUrl == goodUrl && r.assetSize == 48608768, "...it picks VoxDeck-Setup.exe, not the other files");
        check (r.sha256 == sha, "...and GitHub's SHA-256 (lowercased)");
        check (r.notes == "- fixed the rack\n- updates", "...and the notes");
    }
    check (! Updater::parseRelease (json ("v1.2.1", "Other.exe", goodUrl, false, {})).ok, "a release without VoxDeck-Setup.exe isn't offered");
    check (! Updater::parseRelease (json ("v1.2.1", "VoxDeck-Setup.exe", goodUrl, true, {})).ok, "a draft isn't offered");
    check (! Updater::parseRelease (json ("nightly", "VoxDeck-Setup.exe", goodUrl, false, {})).ok, "a non-version tag isn't offered");
    check (! Updater::parseRelease (json ("v1.2.1", "VoxDeck-Setup.exe", "https://evil.example/VoxDeck-Setup.exe", false, {})).ok, "a download link off github.com isn't followed");
    {
        auto r = Updater::parseRelease ("{\"message\":\"Not Found\",\"documentation_url\":\"x\"}");
        check (! r.ok && r.error == "No release published yet", "no releases yet: says so (" + r.error + ")");
    }
    check (! Updater::parseRelease ("<html>rate limited</html>").ok, "garbage from the network isn't a release");

    out ("Checking a download");
    {
        auto dir = logFile.getParentDirectory().getChildFile ("update-test");
        dir.deleteRecursively();
        dir.createDirectory();
        auto f = dir.getChildFile ("VoxDeck-Setup.exe");
        MemoryBlock mb;
        for (int i = 0; i < 100000; ++i) mb.append (&i, 1);
        f.replaceWithData (mb.getData(), mb.getSize());
        Updater::Release r;
        r.ok = true;
        r.assetSize = (int64) mb.getSize();
        r.sha256 = SHA256 (f).toHexString().toLowerCase();
        String err;
        bool ok = Updater::verify (f, r, err);
        check (ok, "right size + right SHA-256: accepted");
        auto bad = r; bad.assetSize += 1;
        ok = Updater::verify (f, bad, err);
        check (! ok, "wrong size: refused (" + err + ")");
        bad = r; bad.sha256 = sha;
        ok = Updater::verify (f, bad, err);
        check (! ok, "wrong SHA-256: refused (" + err + ")");
        f.appendText ("x");
        check (! Updater::verify (f, r, err), "a file changed after download: refused");
        dir.deleteRecursively();
    }
    check (Updater::isDeveloperCopy() == File::getSpecialLocation (File::currentExecutableFile).getParentDirectory().getChildFile ("CMakeLists.txt").existsAsFile(),
           "developer copy detection");

    if (live)
    {
        out ("Live: GitHub's latest release for " + Updater::repo());
        auto r = Updater::fetchLatest (10000);
        out ("  " + (r.ok ? "latest " + r.tag + ", " + String (r.assetSize) + " bytes, sha256 " + (r.sha256.isEmpty() ? String ("(none)") : r.sha256) + "\n  " + r.assetUrl : "error: " + r.error));
        check (r.ok, "GitHub has a release VoxDeck can install");
        check (r.sha256.length() == 64, "...with a SHA-256 to check the download against");
    }
    out (fails == 0 ? "UPDATER: ALL OK" : "UPDATER: FAIL");
    return fails == 0 ? 0 : 1;
}
