// Updates from GitHub Releases - see Updater.h.
#include "Updater.h"
#include "Style.h"

using namespace juce;

#ifndef VOXDECK_UPDATE_REPO
 #define VOXDECK_UPDATE_REPO ""
#endif

namespace Updater
{
Version Version::parse (const String& s)
{
    auto t = s.trim();
    if (t.startsWithIgnoreCase ("v")) t = t.substring (1);
    t = t.upToFirstOccurrenceOf ("-", false, false).upToFirstOccurrenceOf ("+", false, false);
    StringArray parts;
    parts.addTokens (t, ".", "");
    Version v;
    if (parts.isEmpty() || parts.size() > 3) return v;
    for (auto& p : parts) if (p.isEmpty() || ! p.containsOnly ("0123456789")) return v;
    v.major = parts[0].getIntValue();
    v.minor = parts.size() > 1 ? parts[1].getIntValue() : 0;
    v.patch = parts.size() > 2 ? parts[2].getIntValue() : 0;
    return v;
}

bool Version::operator> (const Version& o) const
{
    if (major != o.major) return major > o.major;
    if (minor != o.minor) return minor > o.minor;
    return patch > o.patch;
}

String repo() { return String (VOXDECK_UPDATE_REPO); }
Version current() { return Version::parse (JUCE_APPLICATION_VERSION_STRING); }

Release parseRelease (const String& json)
{
    Release r;
    var v;
    if (JSON::parse (json, v).failed() || ! v.isObject()) { r.error = "GitHub sent something that isn't a release"; return r; }
    if (v.hasProperty ("message") && ! v.hasProperty ("tag_name"))
    {
        r.error = v["message"].toString() == "Not Found" ? String ("No release published yet") : "GitHub: " + v["message"].toString();
        return r;
    }
    r.tag = v["tag_name"].toString();
    r.name = v["name"].toString();
    r.notes = v["body"].toString().replace ("\r\n", "\n");
    r.pageUrl = v["html_url"].toString();
    r.version = Version::parse (r.tag);
    if (! r.version.isValid()) { r.error = "The latest release tag (" + r.tag + ") isn't a version number"; return r; }
    if ((bool) v["draft"] || (bool) v["prerelease"]) { r.error = "The latest release is a draft / pre-release"; return r; }
    if (auto* assets = v["assets"].getArray())
        for (auto& a : *assets)
            if (a["name"].toString().equalsIgnoreCase ("VoxDeck-Setup.exe"))
            {
                r.assetUrl = a["browser_download_url"].toString();
                r.assetSize = (int64) a["size"];
                const auto d = a["digest"].toString();
                if (d.startsWithIgnoreCase ("sha256:")) r.sha256 = d.substring (7).toLowerCase();
            }
    if (r.assetUrl.isEmpty() || ! r.assetUrl.startsWith ("https://github.com/")) { r.error = "Release " + r.tag + " has no VoxDeck-Setup.exe"; return r; }
    r.ok = true;
    return r;
}

static std::unique_ptr<InputStream> open (const String& url, int timeoutMs, int& status, bool api)
{
    status = 0;
    String headers = "User-Agent: VoxDeck-Updater";
    if (api) headers << "\r\nAccept: application/vnd.github+json\r\nX-GitHub-Api-Version: 2022-11-28";
    return URL (url).createInputStream (URL::InputStreamOptions (URL::ParameterHandling::inAddress)
                                            .withExtraHeaders (headers)
                                            .withConnectionTimeoutMs (timeoutMs)
                                            .withNumRedirectsToFollow (8)
                                            .withStatusCode (&status));
}

Release fetchLatest (int timeoutMs)
{
    Release r;
    if (repo().isEmpty()) { r.error = "Updates are off in this build"; return r; }
    int status = 0;
    auto in = open ("https://api.github.com/repos/" + repo() + "/releases/latest", timeoutMs, status, true);
    if (in == nullptr) { r.error = "Couldn't reach GitHub (offline?)"; return r; }
    const auto body = in->readEntireStreamAsString();
    if (status == 404) { r.error = "No release published yet"; return r; }
    if (status == 403 || status == 429) { r.error = "GitHub says: too many checks from this network, try again in an hour"; return r; }
    r = parseRelease (body);
    if (! r.ok && r.error.isEmpty()) r.error = "GitHub answered " + String (status);
    return r;
}

static File updateDir() { return File::getSpecialLocation (File::tempDirectory).getChildFile ("VoxDeck-update"); }

bool verify (const File& f, const Release& r, String& err)
{
    if (! f.existsAsFile()) { err = "The download is missing"; return false; }
    if (r.assetSize > 0 && f.getSize() != r.assetSize) { err = "The download is the wrong size (" + String (f.getSize()) + " of " + String (r.assetSize) + " bytes)"; return false; }
    if (r.sha256.isNotEmpty())
    {
        const auto got = SHA256 (f).toHexString().toLowerCase();
        if (got != r.sha256) { err = "The download doesn't match GitHub's checksum - not installing it"; return false; }
    }
    return true;
}

File download (const Release& r, std::function<bool (float)> keepGoing, String& err)
{
    if (! r.ok) { err = r.error; return {}; }
    auto dir = updateDir();
    dir.createDirectory();
    auto target = dir.getChildFile ("VoxDeck-Setup-" + r.version.toString() + ".exe");
    if (target.existsAsFile() && verify (target, r, err)) return target;   // already fetched earlier
    err = {};
    auto part = target.withFileExtension (".part");
    part.deleteFile();
    int status = 0;
    auto in = open (r.assetUrl, 15000, status, false);
    if (in == nullptr || (status != 0 && status != 200)) { err = "Couldn't download the update (" + String (status) + ")"; return {}; }
    {
        FileOutputStream out (part);
        if (! out.openedOk()) { err = "Can't write to " + dir.getFullPathName(); return {}; }
        HeapBlock<char> buf (1 << 16);
        int64 got = 0;
        for (;;)
        {
            const int n = in->read (buf, 1 << 16);
            if (n <= 0) break;
            out.write (buf, (size_t) n);
            got += n;
            if (keepGoing && ! keepGoing (r.assetSize > 0 ? (float) jlimit (0.0, 1.0, (double) got / (double) r.assetSize) : 0.0f))
            {
                out.flush();
                err = "Cancelled";
                return {};
            }
        }
        out.flush();
    }
    if (! verify (part, r, err)) { part.deleteFile(); return {}; }
    target.deleteFile();
    if (! part.moveFileTo (target)) { err = "Couldn't finish the download"; return {}; }
    return target;
}

bool launchInstaller (const File& setupExe, String& err)
{
    if (! setupExe.existsAsFile()) { err = "The setup file is missing"; return false; }
    if (! setupExe.startAsProcess ("--update")) { err = "Windows wouldn't start the setup"; return false; }
    return true;
}

int cleanOldDownloads (const File& dirIn)
{
    const auto dir = dirIn == File() ? updateDir() : dirIn;
    if (! dir.isDirectory()) return 0;
    int gone = 0;
    for (const auto& e : RangedDirectoryIterator (dir, false, "VoxDeck-Setup-*", File::findFiles))
    {
        const auto f = e.getFile();
        const bool partial = f.hasFileExtension (".part") && f.getLastModificationTime() < Time::getCurrentTime() - RelativeTime::hours (1);
        const auto v = Version::parse (f.getFileNameWithoutExtension().fromFirstOccurrenceOf ("VoxDeck-Setup-", false, false));
        const bool installed = f.hasFileExtension (".exe") && v.isValid() && ! (v > current());
        if ((partial || installed) && f.deleteFile()) ++gone;
    }
    return gone;
}

bool isDeveloperCopy()
{
    return File::getSpecialLocation (File::currentExecutableFile).getParentDirectory().getChildFile ("CMakeLists.txt").existsAsFile();
}

void checkInBackground (std::function<void (const Release&)> onResult, int timeoutMs)
{
    // at most every 6 hours, so restarting VoxDeck a lot doesn't hit GitHub's 60-an-hour limit
    auto stamp = File::getSpecialLocation (File::userApplicationDataDirectory).getChildFile ("VoxDeck").getChildFile ("update-check.txt");
    const auto last = stamp.existsAsFile() ? stamp.loadFileAsString().getLargeIntValue() : (int64) 0;
    const auto now = Time::currentTimeMillis();
    if (repo().isEmpty() || (now - last >= 0 && now - last < (int64) 6 * 3600 * 1000)) return;
    Thread::launch ([stamp, now, timeoutMs, cb = std::move (onResult)]
    {
        auto r = fetchLatest (timeoutMs);
        if (r.ok || r.error == "No release published yet") stamp.replaceWithText (String (now));
        MessageManager::callAsync ([cb, r] { if (cb) cb (r); });
    });
}
}   // namespace Updater

//==============================================================================
namespace
{
    struct LambdaThread : public Thread
    {
        LambdaThread (std::function<void (Thread&)> f) : Thread ("VoxDeck update"), fn (std::move (f)) {}
        void run() override { fn (*this); }
        std::function<void (Thread&)> fn;
    };
}

UpdateComp::UpdateComp (std::function<void()> bq, bool autoInst) : beforeQuit (std::move (bq)), autoInstall (autoInst)
{
    title.setFont (Style::font (17.0f, true));
    title.setColour (Label::textColourId, Theme::text);
    title.setText ("Checking GitHub for updates...", dontSendNotification);
    addAndMakeVisible (title);
    info.setFont (Style::font (12.5f));
    info.setColour (Label::textColourId, Theme::dim);
    info.setJustificationType (Justification::topLeft);
    info.setText ("You have VoxDeck " + Updater::current().toString() + ".", dontSendNotification);
    addAndMakeVisible (info);
    notes.setMultiLine (true);
    notes.setReadOnly (true);
    notes.setScrollbarsShown (true);
    notes.setCaretVisible (false);
    notes.setFont (Style::font (12.5f));
    notes.setColour (TextEditor::backgroundColourId, Theme::well);
    notes.setColour (TextEditor::textColourId, Theme::text);
    notes.setColour (TextEditor::outlineColourId, Theme::line);
    addChildComponent (notes);
    updateBtn.setColour (TextButton::buttonColourId, Theme::accent.darker (0.35f));
    updateBtn.setColour (TextButton::textColourOffId, Theme::ink);
    updateBtn.onClick = [this] { startDownload(); };
    addChildComponent (updateBtn);
    pageBtn.onClick = [this] { if (rel.pageUrl.isNotEmpty()) URL (rel.pageUrl).launchInDefaultBrowser(); };
    addChildComponent (pageBtn);
    closeBtn.onClick = [this] { if (auto* w = findParentComponentOfClass<DialogWindow>()) w->exitModalState (0); };
    addAndMakeVisible (closeBtn);
    bar.setColour (ProgressBar::foregroundColourId, Theme::accent);
    addChildComponent (bar);
    setSize (520, 380);

    auto flag = alive;
    auto sp = SafePointer<UpdateComp> (this);
    Thread::launch ([flag, sp]
    {
        auto r = Updater::fetchLatest();
        MessageManager::callAsync ([flag, sp, r] { if (flag->load() && sp != nullptr) sp->showResult (r); });
    });
    startTimerHz (15);
}

UpdateComp::~UpdateComp()
{
    *alive = false;
    if (worker != nullptr) { worker->signalThreadShouldExit(); worker->stopThread (5000); }
}

void UpdateComp::showResult (const Updater::Release& r)
{
    rel = r;
    state = 1;
    const auto cur = Updater::current();
    pageBtn.setVisible (r.pageUrl.isNotEmpty());
    if (! r.ok)
    {
        title.setText ("Couldn't check for updates", dontSendNotification);
        info.setText (r.error + "\nYou have VoxDeck " + cur.toString() + ".", dontSendNotification);
    }
    else if (! (r.version > cur))
    {
        title.setText ("You're up to date", dontSendNotification);
        info.setText ("VoxDeck " + cur.toString() + " is the newest version" + (r.version == cur ? String() : " (GitHub has " + r.version.toString() + ")") + ".", dontSendNotification);
        notes.setText (r.notes, false);
        notes.setVisible (r.notes.isNotEmpty());
    }
    else
    {
        title.setText ("VoxDeck " + r.version.toString() + " is out", dontSendNotification);
        String i = "You have " + cur.toString() + ". The update is " + String ((double) r.assetSize / (1 << 20), 1) + " MB.";
        if (Updater::isDeveloperCopy())
            i << "\nThis copy runs from its source folder, so it's updated by building there - the setup would install a second copy.";
        else
            i << "\nUPDATE NOW downloads it, closes VoxDeck, installs and starts it again. Your settings, sounds and presets stay.";
        info.setText (i, dontSendNotification);
        notes.setText (r.notes.isNotEmpty() ? r.notes : String ("(no notes)"), false);
        notes.setVisible (true);
        updateBtn.setVisible (! Updater::isDeveloperCopy());
        if (autoInstall && ! Updater::isDeveloperCopy()) { resized(); repaint(); startDownload(); return; }   // one-click path: go straight to downloading
    }
    resized();
    repaint();
}

void UpdateComp::startDownload()
{
    if (state == 2 || ! rel.ok) return;
    state = 2;
    updateBtn.setEnabled (false);
    bar.setVisible (true);
    title.setText ("Downloading VoxDeck " + rel.version.toString() + "...", dontSendNotification);
    resized();
    auto r = rel;
    worker = std::make_unique<LambdaThread> ([this, r] (Thread& t)
    {
        String err;
        auto f = Updater::download (r, [this, &t] (float p) { progress = p; return ! t.threadShouldExit(); }, err);
        if (f == File()) { failText = err; state = 4; return; }
        downloaded = f;
        state = 3;
    });
    worker->startThread();
}

void UpdateComp::timerCallback()
{
    if (progress >= 0.0f) shownProgress = progress.load();
    if (state == 4)
    {
        state = 1;
        title.setText ("Update failed", dontSendNotification);
        info.setText (failText + "\nNothing was changed. You can try again or get it from the release page.", dontSendNotification);
        updateBtn.setEnabled (true);
        bar.setVisible (false);
        resized();
    }
    else if (state == 3)
    {
        state = 5;
        stopTimer();
        String err;
        if (! Updater::launchInstaller (downloaded, err))
        {
            failText = err; state = 4; startTimerHz (15);
            return;
        }
        title.setText ("Installing... VoxDeck restarts in a moment", dontSendNotification);
        if (beforeQuit) beforeQuit();
        JUCEApplication::getInstance()->systemRequestedQuit();
    }
}

void UpdateComp::paint (Graphics& g) { g.fillAll (Theme::bg); }

void UpdateComp::resized()
{
    auto r = getLocalBounds().reduced (18, 14);
    title.setBounds (r.removeFromTop (28));
    info.setBounds (r.removeFromTop (62));
    auto buttons = r.removeFromBottom (32);
    closeBtn.setBounds (buttons.removeFromRight (96));
    buttons.removeFromRight (8);
    if (pageBtn.isVisible()) { pageBtn.setBounds (buttons.removeFromRight (120)); buttons.removeFromRight (8); }
    if (updateBtn.isVisible()) updateBtn.setBounds (buttons.removeFromRight (130));
    r.removeFromBottom (10);
    if (bar.isVisible()) { bar.setBounds (r.removeFromBottom (18)); r.removeFromBottom (8); }
    notes.setBounds (r);
}
