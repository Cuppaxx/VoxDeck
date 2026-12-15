#pragma once
#include <JuceHeader.h>

// Updates from GitHub Releases (public repo, so any PC can check without signing in).
// A release is a tag "v<major>.<minor>.<patch>" with VoxDeck-Setup.exe attached. VoxDeck asks GitHub's API for the
// latest release, compares versions, and - only when the user clicks UPDATE - downloads the setup exe, checks its
// size and SHA-256 against what GitHub reports, runs it with --update (no questions, restarts VoxDeck) and quits.
// Nothing about the user is sent: a plain GET with a generic User-Agent.
namespace Updater
{
    struct Version
    {
        int major = 0, minor = 0, patch = 0;
        static Version parse (const juce::String& s);          // "v1.2.3", "1.2.3", "1.2" -> numbers; junk -> 0.0.0
        bool isValid() const { return major + minor + patch > 0; }
        bool operator> (const Version& o) const;
        bool operator== (const Version& o) const { return major == o.major && minor == o.minor && patch == o.patch; }
        juce::String toString() const { return juce::String (major) + "." + juce::String (minor) + "." + juce::String (patch); }
    };

    struct Release
    {
        Version version;
        juce::String tag, name, notes, pageUrl;
        juce::String assetUrl;              // VoxDeck-Setup.exe download link
        juce::int64 assetSize = 0;
        juce::String sha256;                // lowercase hex from GitHub's asset digest ("" if GitHub didn't give one)
        bool ok = false;
        juce::String error;
    };

    juce::String repo();                    // "owner/name" (VOXDECK_UPDATE_REPO), "" = updates off in this build
    Version current();                      // this build
    Release parseRelease (const juce::String& json);   // GitHub "releases/latest" JSON -> Release (no network)
    Release fetchLatest (int timeoutMs = 8000);        // network; call off the message thread

    // download + verify; progress 0..1 on the calling thread. Returns the file or File() with err set.
    juce::File download (const Release&, std::function<bool (float progress)> keepGoing, juce::String& err);
    bool verify (const juce::File&, const Release&, juce::String& err);   // size + SHA-256
    bool launchInstaller (const juce::File& setupExe, juce::String& err); // runs "<setup> --update"

    // this copy runs from a source checkout (CMakeLists.txt next to it): it's updated by building, not by setup
    bool isDeveloperCopy();

    // setups already installed (this version or older) and half-finished downloads in %TEMP%\VoxDeck-update are
    // deleted (about 46 MB each). Returns how many files went. `dir` empty = the real folder (tests pass their own).
    int cleanOldDownloads (const juce::File& dir = {});

    // the check on startup, at most every few hours, on a background thread; calls back on the message thread
    void checkInBackground (std::function<void (const Release&)> onResult, int timeoutMs = 8000);
}

// Menu > Check for updates: what's out, the notes, UPDATE / later
class UpdateComp : public juce::Component, private juce::Timer
{
public:
    UpdateComp (std::function<void()> beforeQuit, bool autoInstall = false);   // autoInstall: begin downloading as soon as an update is confirmed
    ~UpdateComp() override;
    void paint (juce::Graphics&) override;
    void resized() override;
    void showResult (const Updater::Release&);
private:
    void timerCallback() override;
    void startDownload();
    std::function<void()> beforeQuit;
    bool autoInstall = false;
    juce::Label title, info;
    juce::TextEditor notes;
    juce::TextButton updateBtn { "UPDATE NOW" }, pageBtn { "RELEASE PAGE" }, closeBtn { "LATER" };
    Updater::Release rel;
    std::atomic<float> progress { -1.0f };
    std::atomic<int> state { 0 };           // 0 checking, 1 shown, 2 downloading, 3 done ok, 4 failed
    juce::String failText;
    juce::File downloaded;
    std::unique_ptr<juce::Thread> worker;
    std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>> (true);
    double shownProgress = 0.0;
    juce::ProgressBar bar { shownProgress };
};
