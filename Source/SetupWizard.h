#pragma once
#include <JuceHeader.h>

class MainComponent;
class Engine;

//==============================================================================
// Per-app capture ("Apps" / "Everything else" sources on APP strips) is built in a separate branch.
// The wizard only talks to it through these hooks; when nothing is registered it falls back to
// listing audio sessions itself and labelling the APP strips (the user points each app at the strip's device).
struct AppSourceHooks
{
    struct App { juce::String name, exe, device; bool active = false; };
    static inline std::function<std::vector<App>()> listApps;                              // running apps that play audio
    static inline std::function<bool (Engine&, int app, const App&)> assignApp;            // APP strip `app` captures that process
    static inline std::function<bool (Engine&, int app)> assignEverythingElse;             // ...or everything not on another strip
    static bool available() { return assignApp != nullptr; }
};

//==============================================================================
// Audio-interface specifics (Apollo, Focusrite, RME, UA Console...). Every hook is optional: the main engine can fill them in
// (channel names, locked buffer, control panel); when a hook is empty the wizard asks JUCE's device manager directly, and only
// offers choices the current engine can actually apply (mic input 1 / 2 / 1+2, A1 outputs 1-2).
struct AudioIfaceHooks
{
    static inline std::function<juce::StringArray (Engine&)> inputChannelNames, outputChannelNames;   // driver names of the main device's channels
    static inline std::function<bool (Engine&, int firstChannel, bool stereo)> setMicChannels;          // 0-based; stereo = firstChannel + the next one
    static inline std::function<bool (Engine&, int firstChannel)> setA1Pair;                            // 0-based left channel of the A1 output pair (ASIO)
    static inline std::function<float (Engine&, int firstChannel, bool stereo)> micPeak;                // live 0..1 peak of the chosen channel(s)
    static inline std::function<bool (Engine&)> bufferLocked;                                           // the driver fixes buffer size / sample rate
    static inline std::function<bool (Engine&)> showControlPanel;                                       // open the driver's own panel
};

//==============================================================================
// First-run setup wizard + guided tour. Everything lives in SetupWizard.* and Tour.*; MainComponent only calls
// attach() once, adds two menu items and lets writeUiState() add its two flags to the UI element.
namespace Guide
{
    inline bool openWizardOnStart = false;   // VoxDeck.exe --setup-wizard (the installer runs this)
    inline bool dryRun = false;              // snapshots: never open, change or test devices, never touch the registry
    inline bool pretendNoCable = false;      // snapshots: show the "VB-CABLE missing" page

    // What's installed. Device scans only list names (nothing is opened).
    struct Detected
    {
        juce::StringArray ins, outs, asio;
        juce::String cableIn, cableOut;            // VB-CABLE: "CABLE Input" (playback, B1) / "CABLE Output" (the mic Discord picks)
        juce::String steamOut, steamMic;           // Steam Streaming Microphone: playback side (B2) / recording side (games pick it)
        juce::StringArray voicemeeter;             // VoiceMeeter VAIO playback devices
        juce::String defaultOut;                   // Windows' default playback device (CABLE Input there = everything you hear goes to Discord)
        juce::File flStudio;                       // FL Studio install folder
        juce::Array<juce::File> flSettings;        // FL SETTINGS*.flp, newest first
    };
    Detected detect (Engine&);

    // APP CHANNELS > PICK APPS with per-app capture (Windows 10 2004+). Pure, so --selftest wizard-apps can check it.
    // Discord goes on the DISCORD strip, Spotify on SPOTIFY, other picks on the free strips (DESKTOP first); strips left
    // over get the standard DESKTOP = everything else / DISCORD = Discord.exe / SPOTIFY = Spotify.exe, so nothing picked
    // gives exactly that trio. Always 3 entries (NumApps).
    struct AppPlanEntry { juce::String label, exe; bool everythingElse = false, picked = false; };
    std::vector<AppPlanEntry> planAppStrips (const juce::StringArray& exes, const juce::StringArray& names);
    // Writes a plan to the APP strips: sources, labels and routes (A1 off - the apps keep playing to your headphones themselves,
    // so A1 would double them; a Discord strip is never on B1, or your friends would hear themselves). Doesn't apply devices.
    void applyAppPlan (Engine&, const std::vector<AppPlanEntry>&);
    juce::String describeAppPlan (const std::vector<AppPlanEntry>&);   // "DESKTOP = everything else, DISCORD = Discord, SPOTIFY = Spotify"
    bool isDiscordExe (const juce::String& exe);                       // Discord.exe, DiscordPTB.exe, DiscordCanary.exe

    // Call once from MainComponent's constructor. Opens the wizard on a first run (no session) or with --setup-wizard,
    // reads the remembered flags, adds missing tooltips. Returns true when the wizard is going to show.
    bool attach (MainComponent&, bool hadSession);
    void openWizard (MainComponent&);
    void openTour (MainComponent&);
    void addMissingTooltips (juce::Component& root);
    void writeUiState (juce::XmlElement& ui);    // from MainComponent::saveUiState
    bool tourDone();
    bool wizardDone();
    void setTourDone (Engine&);                  // remembered in the session's UI element

    // --snapshot-guide <dir> [--size WxH]: every wizard page and three tour steps, offscreen, throwaway session.
    void runSnapshots (const juce::StringArray& args, std::function<void()> done);

    // helpers shared by the wizard and the tour
    juce::Rectangle<int> boundsIn (juce::Component& root, juce::Component& c);
    void refreshMixer (MainComponent&);
    void saveSession (Engine&);
    void openGuideFile();   // installer/VoxDeck-Setup-Guide.html next to the exe, in the default browser
    void closeTour();   // the tour calls this when it ends (deletes it on the next message)
}

//==============================================================================
class SetupWizard : public juce::Component, private juce::Timer, private juce::ComponentListener
{
public:
    explicit SetupWizard (MainComponent&);
    ~SetupWizard() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;
    void mouseDown (const juce::MouseEvent&) override;

    void goTo (int page, bool animate = true);
    int currentPage() const { return current; }
    int numPages() const;
    void finishAnimation();
    void redetect();
    void close (bool startTour);

    struct Ctx;
    class Page;

private:
    void timerCallback() override;
    void componentMovedOrResized (juce::Component&, bool, bool) override;
    void layoutPages();
    void updateButtons();
    juce::Rectangle<int> pageArea() const;
    juce::Rectangle<int> stripArea() const;

    MainComponent& mc;
    std::unique_ptr<Ctx> ctx;
    juce::Component holder;   // clips the sliding pages to the panel
    juce::OwnedArray<Page> pages;
    int current = 0, previous = -1, direction = 1;
    double slideStart = 0.0; float slide = 1.0f;
    juce::TextButton back { "BACK" }, next { "NEXT" }, skip { "SKIP SETUP" };
    int tickCount = 0;
};
