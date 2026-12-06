#ifndef NOMINMAX
 #define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
 #define WIN32_LEAN_AND_MEAN
#endif
#define Rectangle WinGdiRectangle_   /* GDI's Rectangle() would clash with juce::Rectangle */
#include <windows.h>
#include <shellapi.h>
#include <mmdeviceapi.h>
#include <audiopolicy.h>
#include <wintrust.h>
#include <softpub.h>
#pragma comment (lib, "wintrust.lib")
#pragma comment (lib, "shell32.lib")
#pragma comment (lib, "ole32.lib")
#undef Rectangle

#include "SetupWizard.h"
#include "Tips.h"
#include "Tour.h"
#include "MainComponent.h"
#include "VoiceFx.h"
#include "MicStartersUi.h"
#include "Anim.h"

using namespace juce;

//==============================================================================
// Windows bits: audio sessions (which apps play audio), Authenticode check, elevated setup
namespace
{
    template <typename T> struct Com
    {
        T* p = nullptr;
        ~Com() { if (p != nullptr) p->Release(); }
        T** operator&() { return &p; }
        T* operator->() const { return p; }
        explicit operator bool() const { return p != nullptr; }
    };

    struct ComInit
    {
        HRESULT hr;
        ComInit() : hr (CoInitializeEx (nullptr, COINIT_APARTMENTTHREADED)) {}
        ~ComInit() { if (SUCCEEDED (hr)) CoUninitialize(); }
    };

    String exeOfProcess (DWORD pid)
    {
        String exe;
        if (HANDLE h = OpenProcess (PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid))
        {
            WCHAR buf[MAX_PATH * 2] {}; DWORD n = (DWORD) std::size (buf);
            if (QueryFullProcessImageNameW (h, 0, buf, &n)) exe = String (buf, (size_t) n);
            CloseHandle (h);
        }
        return exe;
    }

    // Apps with an audio session on any active playback device (what Windows' volume mixer lists). Read-only: no streams are opened.
    std::vector<AppSourceHooks::App> listAudioSessions()
    {
        std::vector<AppSourceHooks::App> apps;
        ComInit com;
        Com<IMMDeviceEnumerator> en;
        if (FAILED (CoCreateInstance (__uuidof (MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof (IMMDeviceEnumerator), (void**) &en))) return apps;
        Com<IMMDeviceCollection> devs;
        if (FAILED (en->EnumAudioEndpoints (eRender, DEVICE_STATE_ACTIVE, &devs))) return apps;
        UINT count = 0; devs->GetCount (&count);
        const auto self = File::getSpecialLocation (File::currentExecutableFile).getFileName();
        for (UINT d = 0; d < count; ++d)
        {
            Com<IMMDevice> dev;
            if (FAILED (devs->Item (d, &dev))) continue;
            Com<IAudioSessionManager2> mgr;
            if (FAILED (dev->Activate (__uuidof (IAudioSessionManager2), CLSCTX_ALL, nullptr, (void**) &mgr))) continue;
            Com<IAudioSessionEnumerator> sessions;
            if (FAILED (mgr->GetSessionEnumerator (&sessions))) continue;
            int n = 0; sessions->GetCount (&n);
            for (int i = 0; i < n; ++i)
            {
                Com<IAudioSessionControl> ctl;
                if (FAILED (sessions->GetSession (i, &ctl))) continue;
                Com<IAudioSessionControl2> ctl2;
                if (FAILED (ctl->QueryInterface (__uuidof (IAudioSessionControl2), (void**) &ctl2))) continue;
                if (ctl2->IsSystemSoundsSession() == S_OK) continue;
                DWORD pid = 0; ctl2->GetProcessId (&pid);
                if (pid == 0 || pid == GetCurrentProcessId()) continue;
                const File exe (exeOfProcess (pid));
                const auto file = exe.getFileName();
                if (file.isEmpty() || file.equalsIgnoreCase (self) || file.equalsIgnoreCase ("audiodg.exe")) continue;
                AudioSessionState st = AudioSessionStateInactive; ctl->GetState (&st);
                bool dup = false;
                for (auto& a : apps) if (a.exe.equalsIgnoreCase (file)) { a.active = a.active || st == AudioSessionStateActive; dup = true; }
                if (dup) continue;
                AppSourceHooks::App a;
                a.exe = file;
                a.name = exe.getFileNameWithoutExtension();
                if (a.name.isNotEmpty()) a.name = a.name.substring (0, 1).toUpperCase() + a.name.substring (1);
                a.active = st == AudioSessionStateActive;
                apps.push_back (a);
            }
        }
        std::stable_sort (apps.begin(), apps.end(), [] (auto& x, auto& y) { return x.active > y.active; });
        return apps;
    }

    bool isValidlySigned (const File& f)
    {
        const auto path = f.getFullPathName();
        WINTRUST_FILE_INFO fi {};
        fi.cbStruct = sizeof (fi);
        fi.pcwszFilePath = path.toWideCharPointer();
        WINTRUST_DATA wd {};
        wd.cbStruct = sizeof (wd);
        wd.dwUIChoice = WTD_UI_NONE;
        wd.fdwRevocationChecks = WTD_REVOKE_NONE;
        wd.dwUnionChoice = WTD_CHOICE_FILE;
        wd.pFile = &fi;
        wd.dwStateAction = WTD_STATEACTION_VERIFY;
        GUID action = WINTRUST_ACTION_GENERIC_VERIFY_V2;
        const LONG r = WinVerifyTrust ((HWND) INVALID_HANDLE_VALUE, &action, &wd);
        wd.dwStateAction = WTD_STATEACTION_CLOSE;
        WinVerifyTrust ((HWND) INVALID_HANDLE_VALUE, &action, &wd);
        return r == ERROR_SUCCESS;
    }

    // Runs `exe` with "runas" (UAC prompt) and waits for it. Returns the exit code, -1 if it couldn't start (or was refused).
    int runElevatedAndWait (const File& exe, Thread& thread)
    {
        const auto path = exe.getFullPathName();
        const auto dir = exe.getParentDirectory().getFullPathName();
        SHELLEXECUTEINFOW sei {};
        sei.cbSize = sizeof (sei);
        sei.fMask = SEE_MASK_NOCLOSEPROCESS;
        sei.lpVerb = L"runas";
        sei.lpFile = path.toWideCharPointer();
        sei.lpDirectory = dir.toWideCharPointer();
        sei.nShow = SW_SHOWNORMAL;
        if (! ShellExecuteExW (&sei) || sei.hProcess == nullptr) return -1;
        while (WaitForSingleObject (sei.hProcess, 250) == WAIT_TIMEOUT)
            if (thread.threadShouldExit()) { CloseHandle (sei.hProcess); return -2; }
        DWORD code = 0; GetExitCodeProcess (sei.hProcess, &code);
        CloseHandle (sei.hProcess);
        return (int) code;
    }

    const String kRunKey ("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run\\VoxDeck");   // same key as Settings

    bool isVirtual (const String& n)
    {
        return n.containsIgnoreCase ("CABLE") || n.containsIgnoreCase ("VoiceMeeter") || n.containsIgnoreCase ("Steam Streaming")
            || n.containsIgnoreCase ("VB-Audio");
    }

    String pick (const StringArray& list, std::initializer_list<const char*> prefs, bool skipVirtual = true)
    {
        for (auto* p : prefs) for (auto& n : list) if (n.containsIgnoreCase (p) && ! (skipVirtual && isVirtual (n))) return n;
        return {};
    }

    String shortName (const String& device, int max = 34)
    {
        if (device.isEmpty()) return "(none)";
        return device.length() <= max ? device : device.substring (0, max - 3).trimEnd() + "...";
    }

    // Devices that would feed VoxDeck's own outputs back into it (a loop) or that are always silent. Empty = fine.
    String micLoopWarning (const Guide::Detected& det, const String& n)
    {
        if (n.isEmpty()) return {};
        if (n.containsIgnoreCase ("CABLE Output") || (det.cableOut.isNotEmpty() && n == det.cableOut))
            return "\"" + n + "\" is VoxDeck's own output to Discord (B1). As the mic it would feed your voice back into itself - pick your real microphone.";
        if (n.containsIgnoreCase ("Steam Streaming Microphone") || (det.steamMic.isNotEmpty() && n == det.steamMic))
            return "\"" + n + "\" is the game mic VoxDeck plays B2 into. As the mic it would loop - pick your real microphone.";
        return {};
    }

    String a1LoopWarning (const Guide::Detected& det, const String& n)
    {
        if (n.isEmpty()) return {};
        if (n.containsIgnoreCase ("CABLE Input") || (det.cableIn.isNotEmpty() && n == det.cableIn))
            return "\"" + n + "\" is the virtual cable into Discord: you'd hear nothing, and Discord would hear everything (itself too). Pick your headphones or speakers.";
        if (n.containsIgnoreCase ("Steam Streaming"))
            return "\"" + n + "\" is a silent virtual device: you'd hear nothing. Pick your headphones or speakers.";
        return {};
    }

    bool discordInstalled() { return File::getSpecialLocation (File::windowsLocalAppData).getChildFile ("Discord").getChildFile ("Update.exe").existsAsFile(); }
    bool spotifyInstalled()
    {
        return File::getSpecialLocation (File::userApplicationDataDirectory).getChildFile ("Spotify").getChildFile ("Spotify.exe").existsAsFile()
            || File::getSpecialLocation (File::windowsLocalAppData).getChildFile ("Microsoft\\WindowsApps\\Spotify.exe").exists();   // Store version
    }

    template <typename T> std::vector<T*> childrenOf (Component& c)
    {
        std::vector<T*> v;
        for (auto* k : c.getChildren()) if (auto* t = dynamic_cast<T*> (k)) v.push_back (t);
        return v;
    }

    void key (TextButton& b, Colour lit = Theme::accent)
    {
        b.setColour (TextButton::buttonOnColourId, lit);
    }

    // a lit (backlit) key that acts as the page's main action
    void litKey (TextButton& b, bool on = true) { key (b); b.setToggleState (on, dontSendNotification); }
}

//==============================================================================
namespace Guide
{
    static bool sWizardDone = false, sTourDone = false;
    static std::unique_ptr<SetupWizard> sWizard;
    static std::unique_ptr<TourOverlay> sTour;

    struct Watcher : ComponentListener
    {
        void componentBeingDeleted (Component& c) override
        {
            c.removeComponentListener (this);
            sTour.reset();
            sWizard.reset();
        }
    };
    static Watcher watcher;

    Detected detect (Engine& e)
    {
        Detected d;
        d.ins = e.inputNames();
        d.outs = e.outputNames();
        d.asio = Engine::asioDriverNames();
        d.defaultOut = e.defaultOutputName();
        for (auto& n : d.outs)
        {
            if (n.containsIgnoreCase ("CABLE Input") && d.cableIn.isEmpty()) d.cableIn = n;
            if (n.containsIgnoreCase ("Steam Streaming Microphone") && d.steamOut.isEmpty()) d.steamOut = n;
            if (n.containsIgnoreCase ("VoiceMeeter")) d.voicemeeter.add (n);
        }
        for (auto& n : d.ins)
        {
            if (n.containsIgnoreCase ("CABLE Output") && d.cableOut.isEmpty()) d.cableOut = n;
            if (n.containsIgnoreCase ("Steam Streaming Microphone") && d.steamMic.isEmpty()) d.steamMic = n;
        }
        if (pretendNoCable) d.cableIn = d.cableOut = {};
        if (d.cableIn.isNotEmpty() && d.cableOut.isEmpty()) d.cableOut = "CABLE Output (VB-Audio Virtual Cable)";
        if (d.steamOut.isNotEmpty() && d.steamMic.isEmpty()) d.steamMic = "Microphone (Steam Streaming Microphone)";

        for (auto base : { File::globalApplicationsDirectory, File::globalApplicationsDirectoryX86 })
        {
            auto il = File::getSpecialLocation (base).getChildFile ("Image-Line");
            if (! il.isDirectory()) continue;
            for (const auto& e : RangedDirectoryIterator (il, false, "FL Studio*", File::findDirectories))
            {
                const auto n = e.getFile().getFileName();
                if (! CharacterFunctions::isDigit (n.substring (10).trim()[0])) continue;   // "FL Studio 21", not "FL Studio ASIO"
                if (d.flStudio == File() || n > d.flStudio.getFileName()) d.flStudio = e.getFile();
            }
        }
        auto home = File::getSpecialLocation (File::userHomeDirectory);
        auto docs = File::getSpecialLocation (File::userDocumentsDirectory);
        for (auto& dir : { home.getChildFile ("Desktop"), docs.getChildFile ("Image-Line\\FL Studio\\Projects"),
                           docs.getChildFile ("Image-Line\\FL Studio\\Projects\\Backup"), docs })
            for (const auto& e : RangedDirectoryIterator (dir, false, "FL SETTINGS*.flp", File::findFiles))
                if (! d.flSettings.contains (e.getFile())) d.flSettings.add (e.getFile());
        std::sort (d.flSettings.begin(), d.flSettings.end(), [] (const File& a, const File& b) { return a.getLastModificationTime() > b.getLastModificationTime(); });
        return d;
    }

    bool isDiscordExe (const String& exe)
    {
        return exe.startsWithIgnoreCase ("Discord") && exe.endsWithIgnoreCase (".exe") && ! exe.containsIgnoreCase ("Setup");
    }

    static bool isSpotifyExe (const String& exe) { return exe.equalsIgnoreCase ("Spotify.exe"); }

    std::vector<AppPlanEntry> planAppStrips (const StringArray& exes, const StringArray& names)
    {
        static_assert (NumApps == 3, "the standard trio is DESKTOP / DISCORD / SPOTIFY");
        const char* labels[NumApps] = { "DESKTOP", "DISCORD", "SPOTIFY" };
        const char* stdExes[NumApps] = { "", "Discord.exe", "Spotify.exe" };   // same as Engine's kAppDefaultExes
        std::vector<AppPlanEntry> plan ((size_t) NumApps);
        bool used[NumApps] = {};
        StringArray seen;
        std::vector<int> rest;
        for (int i = 0; i < exes.size(); ++i)
        {
            const auto exe = exes[i].trim();
            if (exe.isEmpty() || seen.contains (exe, true)) continue;
            seen.add (exe);
            const int slot = isDiscordExe (exe) ? 1 : isSpotifyExe (exe) ? 2 : -1;
            if (slot >= 0 && ! used[slot])
            {
                auto& p = plan[(size_t) slot];
                p.label = labels[slot]; p.exe = exe; p.everythingElse = false; p.picked = true;
                used[slot] = true;
            }
            else rest.push_back (i);
        }
        for (int i : rest)   // other apps: DESKTOP first, then SPOTIFY; DISCORD's strip goes last
        {
            int slot = -1;
            for (int s : { 0, 2, 1 }) if (! used[s]) { slot = s; break; }
            if (slot < 0) break;
            auto name = names[i].trim();
            if (name.isEmpty()) name = exes[i].trim().upToLastOccurrenceOf (".", false, false);
            auto& p = plan[(size_t) slot];
            p.label = name.toUpperCase().substring (0, 10); p.exe = exes[i].trim(); p.everythingElse = false; p.picked = true;
            used[slot] = true;
        }
        for (int s = 0; s < NumApps; ++s)
        {
            if (used[s]) continue;
            auto& p = plan[(size_t) s];
            p.label = labels[s]; p.exe = stdExes[s]; p.everythingElse = s == 0; p.picked = false;
        }
        return plan;
    }

    void applyAppPlan (Engine& e, const std::vector<AppPlanEntry>& plan)
    {
        for (int a = 0; a < NumApps && a < (int) plan.size(); ++a)
        {
            const auto& p = plan[(size_t) a];
            auto& s = e.devices.apps[a];
            auto& strip = e.strips[StripApp1 + a];
            s.label = p.label;
            strip.label = p.label;
            s.device = {};
            s.targets.clear();
            if (! p.everythingElse && p.exe.isNotEmpty()) { AppCap::Target t; t.exe = p.exe; s.targets.push_back (t); }
            e.setAppSourceType (a, p.everythingElse ? AppCap::SourceEverything : AppCap::SourceApps);   // also turns the strip on
            strip.route[BusA1] = false;                              // the app keeps playing to your headphones: A1 would double it
            if (isDiscordExe (p.exe)) strip.route[BusB1] = false;   // Discord into Discord: your friends would hear themselves
        }
        e.markDirty();
    }

    String describeAppPlan (const std::vector<AppPlanEntry>& plan)
    {
        StringArray parts;
        for (auto& p : plan)
            parts.add (p.label + " = " + (p.everythingElse ? String ("everything else") : p.exe.upToLastOccurrenceOf (".", false, false)));
        return parts.joinIntoString (", ");
    }

    Rectangle<int> boundsIn (Component& root, Component& c) { return root.getLocalArea (&c, c.getLocalBounds()); }

    void refreshMixer (MainComponent& mc)
    {
        for (auto* s : childrenOf<StripComp> (mc)) s->refresh();
        for (auto* b : childrenOf<BusComp> (mc)) b->refresh();
        for (auto* h : childrenOf<HwOutComp> (mc)) h->refresh();
    }

    void saveSession (Engine& e)
    {
        if (e.uiState != nullptr) writeUiState (*e.uiState);
        e.markDirty();
        e.save();
    }

    bool tourDone() { return sTourDone; }
    bool wizardDone() { return sWizardDone; }

    void writeUiState (XmlElement& ui)
    {
        ui.setAttribute ("wizardDone", sWizardDone);
        ui.setAttribute ("tourDone", sTourDone);
    }

    void setTourDone (Engine& e) { sTourDone = true; saveSession (e); }

    bool attach (MainComponent& mc, bool hadSession)
    {
        mc.addComponentListener (&watcher);
        if (auto* ui = mc.engine.uiState.get())
        {
            sWizardDone = ui->getBoolAttribute ("wizardDone", hadSession);   // sessions from before the wizard count as set up
            sTourDone = ui->getBoolAttribute ("tourDone", false);
        }
        addMissingTooltips (mc);
        const bool show = openWizardOnStart || (! hadSession && ! MainComponent::headless && Tips::get().allowed (Tips::TourFirstRun, "wizard-autostart"));
        if (show)
        {
            Component::SafePointer<MainComponent> sp (&mc);
            MessageManager::callAsync ([sp] { if (sp != nullptr) openWizard (*sp); });
        }
        openWizardOnStart = false;
        return show;
    }

    void openWizard (MainComponent& mc)
    {
        sTour.reset();
        if (sWizard != nullptr) { sWizard->toFront (true); return; }
        sWizard = std::make_unique<SetupWizard> (mc);
    }

    void openTour (MainComponent& mc)
    {
        sWizard.reset();
        sTour.reset();
        sTour = std::make_unique<TourOverlay> (mc);
    }

    void openGuideFile()
    {
        auto dir = File::getSpecialLocation (File::currentExecutableFile).getParentDirectory();
        for (auto f : { dir.getChildFile ("VoxDeck-Setup-Guide.html"), dir.getChildFile ("installer").getChildFile ("VoxDeck-Setup-Guide.html") })
            if (f.existsAsFile()) { f.startAsProcess(); return; }
        AlertWindow::showMessageBoxAsync (MessageBoxIconType::InfoIcon, "Setup guide", "VoxDeck-Setup-Guide.html isn't next to VoxDeck.exe.");
    }

    void closeTour()
    {
        MessageManager::callAsync ([] { sTour.reset(); });
    }
}

//==============================================================================
// Small widgets
namespace
{
    // A device list in a recessed well: radio LED, name, VIRTUAL tag. Click to pick, wheel to scroll.
    class DeviceList : public Component
    {
    public:
        std::function<void (const String&)> onPick;
        void setItems (const StringArray& names, const String& sel)
        {
            items.clear();
            for (auto& n : names) if (! isVirtual (n)) items.add (n);   // real devices first
            for (auto& n : names) if (isVirtual (n)) items.add (n);
            selected = sel;
            scroll = 0;
            repaint();
        }
        void setSelected (const String& s) { selected = s; repaint(); }
        String getSelected() const { return selected; }
        bool dimmed = false;

        void paint (Graphics& g) override
        {
            auto r = getLocalBounds().toFloat();
            Style::well (g, r, 5.0f);
            Graphics::ScopedSaveState ss (g);
            g.reduceClipRegion (getLocalBounds().reduced (3));
            for (int i = 0; i < items.size(); ++i)
            {
                auto row = rowBounds (i);
                if (row.getBottom() < 0 || row.getY() > getHeight()) continue;
                const bool sel = items[i] == selected, hov = i == hover, virt = isVirtual (items[i]);
                if (sel) Style::litFill (g, row.toFloat().reduced (3.0f, 1.5f), 3.0f, Theme::accent.withAlpha (0.35f));
                else if (hov) { g.setColour (Colours::white.withAlpha (0.045f)); g.fillRoundedRectangle (row.toFloat().reduced (3.0f, 1.5f), 3.0f); }
                Style::led (g, row.removeFromLeft (30).toFloat().withSizeKeepingCentre (10.0f, 10.0f), Theme::accent, sel ? 1.0f : 0.0f);
                if (virt)
                {
                    auto tag = row.removeFromRight (74).reduced (8, 7).toFloat();
                    g.setColour (Theme::accent2.withAlpha (0.12f)); g.fillRoundedRectangle (tag, 3.0f);
                    g.setColour (Theme::accent2.withAlpha (0.7f)); g.drawRoundedRectangle (tag, 3.0f, 1.0f);
                    g.setFont (Style::font (9.5f, true));
                    g.drawText ("VIRTUAL", tag, Justification::centred);
                }
                g.setColour ((sel ? Theme::text : virt ? Theme::dim : Theme::text.withAlpha (0.85f)).withMultipliedAlpha (dimmed ? 0.45f : 1.0f));
                g.setFont (Style::font (13.5f, sel));
                g.drawFittedText (items[i], row.withTrimmedRight (6), Justification::centredLeft, 1, 0.8f);
            }
            if (items.isEmpty())
            {
                g.setColour (Theme::dim);
                g.setFont (Style::font (13.0f));
                g.drawText ("No devices found", getLocalBounds(), Justification::centred);
            }
            if (maxScroll() > 0)   // thin scroll indicator
            {
                const float h = (float) getHeight() - 8.0f, total = (float) (items.size() * rowH);
                const float th = jmax (20.0f, h * h / total), ty = 4.0f + (h - th) * (float) scroll / (float) maxScroll();
                g.setColour (Theme::line.brighter (0.3f));
                g.fillRoundedRectangle ((float) getWidth() - 6.0f, ty, 3.0f, th, 1.5f);
            }
        }
        void mouseMove (const MouseEvent& e) override { const int h = rowAt (e.y); if (h != hover) { hover = h; repaint(); } }
        void mouseExit (const MouseEvent&) override { hover = -1; repaint(); }
        void mouseDown (const MouseEvent& e) override
        {
            const int i = rowAt (e.y);
            if (i < 0 || dimmed) return;
            selected = items[i];
            repaint();
            if (onPick) onPick (selected);
        }
        void mouseWheelMove (const MouseEvent&, const MouseWheelDetails& w) override
        {
            scroll = jlimit (0, maxScroll(), scroll - roundToInt (w.deltaY * 120.0f));
            repaint();
        }

    private:
        static constexpr int rowH = 30;
        Rectangle<int> rowBounds (int i) const { return { 4, 4 + i * rowH - scroll, getWidth() - 8, rowH }; }
        int rowAt (int y) const { const int i = (y - 4 + scroll) / rowH; return i >= 0 && i < items.size() ? i : -1; }
        int maxScroll() const { return jmax (0, items.size() * rowH + 8 - getHeight()); }
        StringArray items;
        String selected;
        int hover = -1, scroll = 0;
    };

    // Big LED level meter with a dB scale, fed peak values (0..1).
    class LevelMeter : public Component
    {
    public:
        void push (float peak)
        {
            const float db = Decibels::gainToDecibels (peak, -60.0f);
            const float v = jlimit (0.0f, 1.0f, (db + 60.0f) / 60.0f);
            level = v > level ? v : level * 0.86f;
            if (v >= hold) { hold = v; holdTicks = 30; } else if (--holdTicks <= 0) hold = jmax (level, hold - 0.02f);
            repaint();
        }
        void paint (Graphics& g) override
        {
            auto r = getLocalBounds().toFloat();
            auto scale = r.removeFromBottom (16.0f);
            Style::well (g, r, 4.0f);
            auto in = r.reduced (6.0f, 6.0f);
            const int n = 40;
            const float w = in.getWidth() / n;
            for (int i = 0; i < n; ++i)
            {
                const float pos = (i + 0.5f) / n;
                const auto c = pos > 0.9f ? Theme::danger : pos > 0.7f ? Theme::accent2 : Theme::good;
                auto seg = Rectangle<float> (in.getX() + i * w + 1.0f, in.getY(), w - 2.0f, in.getHeight());
                const bool lit = pos <= level || std::abs (pos - hold) < 0.5f / n;
                g.setColour (lit ? c : c.withAlpha (0.10f));
                g.fillRoundedRectangle (seg, 1.5f);
                if (lit) { g.setColour (Colours::white.withAlpha (0.18f)); g.fillRect (seg.withHeight (seg.getHeight() * 0.35f)); }
            }
            g.setFont (Style::font (9.5f));
            g.setColour (Theme::dim);
            for (int db : { -60, -40, -20, -12, -6, 0 })
            {
                const float x = in.getX() + in.getWidth() * (db + 60.0f) / 60.0f;
                g.drawText (String (db), Rectangle<float> (x - 18.0f, scale.getY() + 2.0f, 36.0f, 12.0f), Justification::centred);
            }
        }
    private:
        float level = 0.0f, hold = 0.0f; int holdTicks = 0;
    };

    // A device name in a recessed chip with a COPY key.
    class Chip : public Component
    {
    public:
        Chip()
        {
            copy.setTooltip ("Copy the exact device name");
            copy.onClick = [this]
            {
                SystemClipboard::copyTextToClipboard (text);
                copy.setButtonText ("COPIED");
                Component::SafePointer<Chip> sp (this);
                Timer::callAfterDelay (1200, [sp] { if (sp != nullptr) sp->copy.setButtonText ("COPY"); });
            };
            addAndMakeVisible (copy);
        }
        void set (const String& cap, const String& t) { caption = cap; text = t; copy.setEnabled (t.isNotEmpty()); setTooltip (t); repaint(); }
        void setTooltip (const String& t) { copy.setTooltip (t.isNotEmpty() ? "Copy \"" + t + "\"" : String()); }
        void paint (Graphics& g) override
        {
            auto r = getLocalBounds();
            g.setColour (Theme::dim);
            g.setFont (Style::font (10.5f, true));
            g.drawText (caption.toUpperCase(), r.removeFromTop (15), Justification::centredLeft);
            auto chip = r.toFloat().reduced (0.0f, 1.0f);
            Style::well (g, chip, 4.0f);
            g.setColour (text.isNotEmpty() ? Theme::accent : Theme::dim);
            g.setFont (Style::font (12.5f, true));
            g.drawFittedText (text.isNotEmpty() ? text : "(not installed)", chip.toNearestInt().reduced (9, 0).withTrimmedRight (66), Justification::centredLeft, 1, 0.75f);
        }
        void resized() override { copy.setBounds (getLocalBounds().withTrimmedTop (15).removeFromRight (64).reduced (4, 4)); }
        TextButton copy { "COPY" };
        String caption, text;
    };

    void drawCaption (Graphics& g, const String& s, Rectangle<int> r) { Style::engraved (g, s, r, Justification::centredLeft, 11.0f, Theme::dim.brighter (0.25f)); }

    void drawBody (Graphics& g, const String& s, Rectangle<int> r, int lines = 4, float size = 13.5f, Colour c = Theme::dim.brighter (0.35f))
    {
        g.setColour (c);
        g.setFont (Style::font (size));
        g.drawFittedText (s, r, Justification::topLeft, lines, 1.0f);
    }

    // a status card: LED + headline + text in a well
    void drawStatus (Graphics& g, Rectangle<int> r, bool ok, const String& head, const String& text)
    {
        Style::well (g, r.toFloat(), 6.0f);
        auto in = r.reduced (14, 10);
        Style::led (g, in.removeFromLeft (16).withSizeKeepingCentre (12, 12).toFloat().withY ((float) in.getY() + 5.0f), ok ? Theme::good : Theme::accent2, 1.0f);
        in.removeFromLeft (10);
        g.setColour (Theme::text);
        g.setFont (Style::font (15.0f, true));
        g.drawText (head, in.removeFromTop (22), Justification::centredLeft);
        drawBody (g, text, in, 4, 13.0f);
    }
}

//==============================================================================
struct SetupWizard::Ctx
{
    Ctx (MainComponent& m, SetupWizard& w) : mc (m), engine (m.engine), wiz (w) {}
    MainComponent& mc;
    Engine& engine;
    SetupWizard& wiz;
    Guide::Detected det;
    StringArray problems;

    // apply engine.devices (unless snapshotting) and write the session
    void apply()
    {
        if (Guide::dryRun) { problems.clear(); return; }
        problems = engine.applyDevices();
        Guide::refreshMixer (mc);
        Guide::saveSession (engine);
    }
    HwOutComp* hwOut() { auto v = childrenOf<HwOutComp> (mc); return v.empty() ? nullptr : v.front(); }
};

class SetupWizard::Page : public Component
{
public:
    Page (Ctx& c, const String& k, const String& t, const String& s) : ctx (c), stepName (k), title (t), subtitle (s) {}
    virtual void enter() {}
    virtual void commit() {}
    virtual void tick() {}
    virtual void paintContent (Graphics&, Rectangle<int>) {}
    virtual void layout (Rectangle<int>) {}

    void paint (Graphics& g) override
    {
        auto r = getLocalBounds();
        auto head = r.removeFromTop (headH);
        g.setColour (Theme::text);
        g.setFont (Style::display (27.0f));
        g.drawText (title, head.removeFromTop (36), Justification::centredLeft);
        drawBody (g, subtitle, head.withTrimmedTop (2), 2, 14.0f);
        paintContent (g, content());
    }
    void resized() override { layout (content()); }
    Rectangle<int> content() const { return getLocalBounds().withTrimmedTop (headH); }

    Ctx& ctx;
    String stepName, title, subtitle;
    static constexpr int headH = 74;
};

namespace
{
    using Page = SetupWizard::Page;
    using Ctx = SetupWizard::Ctx;

    // ---- audio interface helpers (hooks first, JUCE's device manager as the fallback)
    AudioIODevice* mainDevice (Engine& e) { return e.deviceManager.getCurrentAudioDevice(); }

    StringArray channelNames (Engine& e, bool input)
    {
        auto& hook = input ? AudioIfaceHooks::inputChannelNames : AudioIfaceHooks::outputChannelNames;
        StringArray n;
        if (hook) n = hook (e);
        if (n.isEmpty()) if (auto* d = mainDevice (e)) n = input ? d->getInputChannelNames() : d->getOutputChannelNames();
        if (n.isEmpty()) n = input ? StringArray { "Input 1", "Input 2" } : StringArray { "Output 1", "Output 2" };
        return n;
    }

    struct Chan { String label; int first; bool stereo; bool usable; };

    // mono entries for each channel, stereo entries for each pair (1+2, 3+4...); `usable` = this engine can apply it
    std::vector<Chan> channelChoices (Engine& e, bool input, bool allowMono)
    {
        const auto names = channelNames (e, input);
        std::vector<Chan> v;
        const bool hook = input ? (bool) AudioIfaceHooks::setMicChannels : (bool) AudioIfaceHooks::setA1Pair;
        auto nm = [&] (int i) { return i < names.size() && names[i].isNotEmpty() ? names[i] : String (input ? "Input " : "Output ") + String (i + 1); };
        if (allowMono)
            for (int i = 0; i < names.size() && i < 64; ++i)
                v.push_back ({ "Mono:  " + nm (i), i, false, hook || i <= 1 });
        for (int i = 0; i + 1 < names.size() && i < 64; i += 2)
            v.push_back ({ (input ? "Stereo:  " : "") + nm (i) + "  +  " + nm (i + 1), i, true, hook || i == 0 });
        return v;
    }

    // what the driver says about its buffer, and whether we should let the user change it
    struct DriverInfo { bool locked = false; bool open = false; int buffer = 0; double rate = 0; };
    DriverInfo driverInfo (Engine& e)
    {
        DriverInfo di;
        if (auto* d = mainDevice (e))
        {
            di.open = true;
            di.buffer = d->getCurrentBufferSizeSamples();
            di.rate = d->getCurrentSampleRate();
            di.locked = e.isAsio() && d->getAvailableBufferSizes().size() <= 1;
        }
        if (AudioIfaceHooks::bufferLocked) di.locked = AudioIfaceHooks::bufferLocked (e);
        return di;
    }

    bool controlPanelAvailable (Engine& e)
    {
        if (AudioIfaceHooks::showControlPanel) return e.isAsio();
        auto* d = mainDevice (e);
        return d != nullptr && d->hasControlPanel();
    }

    bool openControlPanel (Engine& e)
    {
        if (AudioIfaceHooks::showControlPanel) return AudioIfaceHooks::showControlPanel (e);
        if (auto* d = mainDevice (e)) if (d->hasControlPanel()) return d->showControlPanel();
        return false;
    }

    //==========================================================================
    class WelcomePage : public Page
    {
    public:
        explicit WelcomePage (Ctx& c) : Page (c, "WELCOME", "Welcome to VoxDeck", "Two minutes and your mic, headphones and Discord are wired up. Everything here can be changed later from the mixer.")
        {
            rescan.setTooltip ("Look for devices and FL Studio again (after installing something)");
            rescan.onClick = [this] { ctx.wiz.redetect(); };
            addAndMakeVisible (rescan);
        }
        void layout (Rectangle<int> r) override
        {
            auto right = r.withTrimmedLeft (jmin (330, r.getWidth() / 3) + 24);
            rescan.setBounds (right.getRight() - 96, right.getY() - 2, 96, 26);
        }
        void paintContent (Graphics& g, Rectangle<int> r) override
        {
            auto left = r.removeFromLeft (jmin (330, r.getWidth() / 3));
            r.removeFromLeft (24);
            // identity
            {
                auto l = left.reduced (6, 0);
                const float es = (float) jmin (150, l.getHeight() / 3);
                auto emb = l.removeFromTop ((int) es + 16).toFloat().withSizeKeepingCentre (es, es);
                Style::logoEmblem (g, emb, 0.8f);
                const float wh = 40.0f;
                const float ww = Style::wordmarkWidth (wh);
                Style::logoWordmark (g, Rectangle<float> ((float) l.getCentreX() - ww * 0.5f, (float) l.getY() + 2.0f, ww, wh));
                l.removeFromTop (50);
                Style::engraved (g, "DEVELOPED BY CUPPAX", l.removeFromTop (18), Justification::centred, 11.5f, Theme::accent2);
                Style::engraved (g, "v" + JUCEApplication::getInstance()->getApplicationVersion(), l.removeFromTop (16), Justification::centred, 10.0f);
                l.removeFromTop (14);
                drawBody (g, "A Voicemeeter-style mixer with an FL Studio workspace, built for using your DAW chain on Discord. "
                             "Your voice goes out on B1 (Discord) and B2 (games), and you hear everything on A1.",
                          l, 6, 13.5f);
            }
            // what's on this PC
            drawCaption (g, "WHAT'S ON THIS PC", r.removeFromTop (22));
            r.removeFromTop (8);
            auto& d = ctx.det;
            struct Row { String name, detail; int state; };   // 2 found, 1 missing (needed), 0 optional / not found
            StringArray vm; for (auto& v : d.voicemeeter) vm.add (v.upToFirstOccurrenceOf (" (", false, false));
            String fl = d.flStudio.exists() ? d.flStudio.getFileName() + " in " + d.flStudio.getParentDirectory().getFullPathName() : String ("Not found");
            if (! d.flSettings.isEmpty())
                fl << "  -  " << d.flSettings.size() << " FL SETTINGS project" << (d.flSettings.size() > 1 ? "s" : "") << ": " << d.flSettings[0].getFileName();
            else fl << "  -  no FL SETTINGS*.flp found (you can import any project later)";
            Row rows[] = {
                { "Voicemeeter (VB-Audio)", vm.isEmpty() ? String ("Not installed - not needed, VoxDeck has its own app channels")
                                                          : String (vm.size()) + " virtual channels: " + vm.joinIntoString (", "), vm.isEmpty() ? 0 : 2 },
                { "VB-CABLE (virtual mic for Discord)", d.cableIn.isNotEmpty() ? d.cableIn + "  ->  Discord picks \"" + d.cableOut + "\""
                                                                                : String ("Not installed - needed for Discord. Page 4 can install it (free, from vb-audio.com)."), d.cableIn.isNotEmpty() ? 2 : 1 },
                { "Steam Streaming Microphone", d.steamOut.isNotEmpty() ? "B2 plays into it, games and Chrome pick \"" + d.steamMic + "\""
                                                                       : String ("Not found - optional (comes with Steam); lets games hear you separately"), d.steamOut.isNotEmpty() ? 2 : 0 },
                { "ASIO drivers", d.asio.isEmpty() ? String ("None - Windows Audio (Low Latency) works fine") : d.asio.joinIntoString (", "), d.asio.isEmpty() ? 0 : 2 },
                { "FL Studio", fl, d.flStudio.exists() || ! d.flSettings.isEmpty() ? 2 : 0 } };
            const int rowH = jmin (66, r.getHeight() / 5);
            for (auto& row : rows)
            {
                auto rr = r.removeFromTop (rowH).reduced (0, 3);
                Style::well (g, rr.toFloat(), 5.0f);
                auto in = rr.reduced (12, 6);
                const auto col = row.state == 2 ? Theme::good : row.state == 1 ? Theme::accent2 : Theme::dim;
                Style::led (g, in.removeFromLeft (14).withSizeKeepingCentre (11, 11).toFloat(), col, row.state == 0 ? 0.25f : 1.0f);
                in.removeFromLeft (10);
                auto tag = in.removeFromRight (96).withSizeKeepingCentre (90, 20).toFloat();
                g.setColour (col.withAlpha (0.12f)); g.fillRoundedRectangle (tag, 3.0f);
                g.setColour (col.withAlpha (0.8f)); g.drawRoundedRectangle (tag, 3.0f, 1.0f);
                g.setFont (Style::font (10.0f, true));
                g.drawText (row.state == 2 ? "FOUND" : row.state == 1 ? "MISSING" : "OPTIONAL", tag, Justification::centred);
                g.setColour (Theme::text);
                g.setFont (Style::font (14.0f, true));
                g.drawText (row.name, in.removeFromTop (in.getHeight() / 2), Justification::bottomLeft);
                g.setColour (Theme::dim.brighter (0.2f));
                g.setFont (Style::font (12.5f));
                g.drawFittedText (row.detail, in.withTrimmedRight (8), Justification::topLeft, 1, 0.8f);
            }
        }
    private:
        TextButton rescan { "RE-SCAN" };
    };

    //==========================================================================
    class MicPage : public Page
    {
    public:
        explicit MicPage (Ctx& c) : Page (c, "MIC", "Your microphone", "Pick the mic you talk into and say something - the meter is live. The mic also drives the mixer's clock.")
        {
            list.onPick = [this] (const String& n)
            {
                loopWarn = micLoopWarning (ctx.det, n);   // VoxDeck's own cable as the mic would loop: refuse it
                if (loopWarn.isNotEmpty()) { list.setSelected (ctx.engine.devices.micIn); repaint(); return; }
                ctx.engine.devices.micIn = n; ctx.apply(); repaint();
            };
            addAndMakeVisible (list);
            addAndMakeVisible (meter);
            channel.setTooltip ("Which input (mono) or pair (stereo) of your interface your mic is plugged into, by the name the driver gives it.");
            channel.onChange = [this] { pickChannel (channel.getSelectedId() - 1); };
            addAndMakeVisible (channel);
            const auto names = VoiceFx::presetNames();
            voices.add (new TextButton ("OFF"));
            for (auto& n : names) voices.add (new TextButton (n.toUpperCase()));
            for (int i = 0; i < voices.size(); ++i)
            {
                auto* b = voices[i];
                key (*b);
                b->setTooltip (i == 0 ? String ("No voice preset (your own FX chain only)") : "Built-in " + names[i - 1] + " voice, added to the end of the MIC chain");
                b->onClick = [this, i] { setVoice (i - 1); };
                addAndMakeVisible (b);
            }
            // mic starter presets (fx-suite): your mic model -> a tuned MIC chain, then calibrate / compare
            starter.addItem ("Pick your mic model...", 1);
            for (int i = 0; i < (int) MicStarters::mics().size(); ++i)
                starter.addItem (MicStarters::mics()[(size_t) i].brand + " " + MicStarters::mics()[(size_t) i].model, i + 2);
            starter.setSelectedId (1, dontSendNotification);
            starter.setTooltip ("A starter MIC chain tuned for your microphone (EQ, de-esser, compressor, denoise). It replaces the MIC insert; you can undo it from + VOXDECK FX.");
            starter.onChange = [this] { applyStarter(); };
            addAndMakeVisible (starter);
            variant.addItemList ({ "Natural", "Broadcast", "Noisy room" }, 1);
            variant.setSelectedId (1, dontSendNotification);
            variant.onChange = [this] { if (starter.getSelectedId() > 1) applyStarter(); };
            addAndMakeVisible (variant);
            key (calibrate);
            calibrate.setTooltip ("10 seconds: 3 s of quiet, then read one sentence. Fits the thresholds and the level to your voice.");
            calibrate.onClick = [this]
            {
                if (Guide::dryRun) return;
                MicStarters::showCalibrate (ctx.engine.micChain, getTopLevelComponent(),
                                            [this] (AudioBuffer<float> b, double sr) { ctx.engine.soundboard.previewSound (std::move (b), sr); },
                                            [this] { Guide::refreshMixer (ctx.mc); Guide::saveSession (ctx.engine); });
            };
            addAndMakeVisible (calibrate);
            key (compare);
            compare.setClickingTogglesState (true);
            compare.setTooltip ("Hold it on to hear your mic without the chain, level-matched (only you hear the difference on A1 as you talk)");
            compare.onClick = [this] { MicStarters::compareFor (ctx.engine.micChain).setBypassed (compare.getToggleState()); };
            addAndMakeVisible (compare);
            import.setTooltip ("Bring in your FL Studio mixer chain and sounds (you choose what)");
            import.onClick = [this] { ctx.mc.importFlp (true); };
            addAndMakeVisible (import);
        }
        void enter() override
        {
            auto& d = ctx.engine.devices;
            if (d.micIn.isEmpty() && ! Guide::dryRun)
            {
                d.micIn = pick (ctx.det.ins, { "AudioBox", "Microphone (Realtek", "Microphone", "Mic" });
                if (d.micIn.isNotEmpty()) ctx.apply();
            }
            list.setItems (ctx.det.ins, d.micIn.isNotEmpty() ? d.micIn : pick (ctx.det.ins, { "AudioBox", "Microphone (Realtek", "Microphone", "Mic" }));
            loopWarn = ctx.engine.isAsio() ? String() : micLoopWarning (ctx.det, d.micIn);   // a loop left over from an older setup
            fillChannels();
            refreshVoices();
        }
        void tick() override
        {
            auto& m = ctx.engine.strips[StripMic].meter;
            float peak = jmax (m.l.exchange (0.0f), m.r.exchange (0.0f));
            if (AudioIfaceHooks::micPeak) peak = AudioIfaceHooks::micPeak (ctx.engine, selFirst, selStereo);   // the chosen channel itself
            if (Guide::dryRun) peak = 0.28f + 0.05f * std::sin ((float) ++demo * 0.3f);   // snapshots: a voice-ish level instead of silence
            meter.push (peak);
        }
        void layout (Rectangle<int> r) override
        {
            auto left = r.removeFromLeft (r.getWidth() * 52 / 100);
            list.setBounds (left.withTrimmedTop (24));
            r.removeFromLeft (28);
            r.removeFromTop (24);
            meter.setBounds (r.removeFromTop (52));
            r.removeFromTop (46);
            channel.setBounds (r.removeFromTop (28));
            r.removeFromTop (66);
            auto row1 = r.removeFromTop (30); r.removeFromTop (6);
            auto row2 = r.removeFromTop (30);
            const int w = (r.getWidth() - 3 * 6) / 4;
            for (int i = 0; i < voices.size(); ++i)
            {
                auto& row = i < 4 ? row1 : row2;
                voices[i]->setBounds (row.removeFromLeft (w)); row.removeFromLeft (6);
            }
            r.removeFromTop (28);
            {
                auto row = r.removeFromTop (28);
                starter.setBounds (row.removeFromLeft (row.getWidth() * 45 / 100)); row.removeFromLeft (6);
                variant.setBounds (row.removeFromLeft (row.getWidth() * 40 / 100)); row.removeFromLeft (6);
                calibrate.setBounds (row.removeFromLeft ((row.getWidth() - 6) / 2)); row.removeFromLeft (6);
                compare.setBounds (row);
            }
            r.removeFromTop (26);
            importArea = r.removeFromTop (58);
            import.setBounds (importArea.removeFromLeft (jmin (240, importArea.getWidth())).withHeight (32));
        }
        void paintContent (Graphics& g, Rectangle<int> r) override
        {
            drawCaption (g, "MICROPHONE", r.withHeight (18));
            auto right = r.withTrimmedLeft (r.getWidth() * 52 / 100 + 28);
            drawCaption (g, "LIVE LEVEL  (talk normally - aim for the amber zone on loud words)", right.withHeight (18));
            drawCaption (g, "MIC INPUT CHANNEL", { right.getX(), meter.getBottom() + 22, right.getWidth(), 18 });
            drawBody (g, channelNote, { right.getX(), channel.getBottom() + 2, right.getWidth(), 30 }, 2, 11.0f);
            drawCaption (g, "QUICK VOICE PRESET", { right.getX(), channel.getBottom() + 44, right.getWidth(), 18 });
            drawCaption (g, "MIC STARTER PRESET  (optional)", { right.getX(), starter.getY() - 22, right.getWidth(), 18 });
            drawCaption (g, "FL STUDIO", { right.getX(), import.getY() - 22, right.getWidth(), 18 });
            const auto& fl = ctx.det.flSettings;
            drawBody (g, fl.isEmpty() ? String ("No FL SETTINGS project found - you can pick any .flp.")
                                      : "Found " + fl[0].getFileName() + " (" + fl[0].getLastModificationTime().toString (true, false) + ")",
                      { import.getRight() + 14, import.getY(), right.getRight() - import.getRight() - 14, 34 }, 2, 12.5f);
            const auto warn = loopWarn.isNotEmpty() ? loopWarn : ctx.problems.joinIntoString ("\n");
            if (warn.isNotEmpty())
                drawBody (g, warn, { right.getX(), import.getBottom() + 10, right.getWidth(), 40 }, 3, 12.5f, Theme::danger);
        }
    private:
        void fillChannels()
        {
            auto& d = ctx.engine.devices;
            choices = channelChoices (ctx.engine, true, true);
            if (! AudioIfaceHooks::setMicChannels) { selFirst = d.micChannels == 1 ? 1 : 0; selStereo = d.micChannels >= 2; }
            else { selFirst = d.micChannels == 1 ? d.micInB : d.micInA; selStereo = d.micChannels == 2; }   // what the mic really uses now (it was always "Mono: input 1", even while running stereo)
            channel.clear (dontSendNotification);
            int sel = 0;
            for (int i = 0; i < (int) choices.size(); ++i)
            {
                auto& c = choices[(size_t) i];
                channel.addItem (c.label + (c.usable ? "" : "   (needs a newer VoxDeck engine)"), i + 1);
                channel.setItemEnabled (i + 1, c.usable);
                if (c.first == selFirst && c.stereo == selStereo) sel = i;
            }
            channel.setSelectedId (sel + 1, dontSendNotification);
            const auto driver = ctx.engine.isAsio() ? ctx.engine.devices.asioDriver : ctx.engine.devices.micIn;
            channelNote = ctx.engine.isAsio() ? "Channels of \"" + driver + "\", by the driver's own names. Stereo pairs are for stereo sources; a single mic is mono."
                                              : "USB mics and onboard audio use Windows Audio (low latency). Interfaces with their own driver (Apollo, Focusrite, RME...) are on the next page's ASIO list.";
        }
        void pickChannel (int i)
        {
            if (i < 0 || i >= (int) choices.size() || ! choices[(size_t) i].usable) return;
            auto& c = choices[(size_t) i];
            selFirst = c.first; selStereo = c.stereo;
            if (AudioIfaceHooks::setMicChannels) AudioIfaceHooks::setMicChannels (ctx.engine, c.first, c.stereo);
            else ctx.engine.devices.micChannels = c.stereo ? 2 : c.first;
            ctx.apply();
            repaint();
        }
        void setVoice (int p)
        {
            auto& chain = ctx.engine.micChain;
            auto s = chain.findKind ("voicefx");
            if (p < 0) { if (s != nullptr) s->enabled = false; }
            else if (s == nullptr) chain.add (chain.makeVoiceFxSlot (p));
            else if (auto* v = dynamic_cast<VoiceFx*> (s->proc.get()))
            {
                v->applyPreset (p);
                s->name = "Voice: " + VoiceFx::presetNames()[p];
                s->enabled = true;
                if (chain.onChange) chain.onChange();
            }
            Guide::refreshMixer (ctx.mc);
            Guide::saveSession (ctx.engine);
            refreshVoices();
        }
        void refreshVoices()
        {
            auto s = ctx.engine.micChain.findKind ("voicefx");
            auto* vf = s != nullptr ? dynamic_cast<VoiceFx*> (s->proc.get()) : nullptr;
            const int cur = (vf != nullptr && s->enabled.load()) ? vf->currentPreset() : -1;
            for (int i = 0; i < voices.size(); ++i) voices[i]->setToggleState (i - 1 == cur, dontSendNotification);
        }
        void applyStarter()
        {
            const int mi = starter.getSelectedId() - 2;
            if (mi < 0 || Guide::dryRun) return;
            MicStarters::apply (ctx.engine.micChain, mi, (MicStarters::Variant) jlimit (0, 2, variant.getSelectedId() - 1));
            const auto& m = MicStarters::mics()[(size_t) mi];
            if (MicStarters::showTip && m.tip.isNotEmpty()) MicStarters::showTip ("mic:" + m.id(), m.tip);
            Guide::refreshMixer (ctx.mc);
            Guide::saveSession (ctx.engine);
            repaint();
        }
        ComboBox starter, variant;
        TextButton calibrate { "CALIBRATE" }, compare { "COMPARE" };
        DeviceList list;
        LevelMeter meter;
        ComboBox channel;
        std::vector<Chan> choices;
        int selFirst = 0; bool selStereo = false;
        String channelNote, loopWarn;
        OwnedArray<TextButton> voices;
        TextButton import { "IMPORT MY FL PROJECT" };
        Rectangle<int> importArea;
        int demo = 0;
    };

    //==========================================================================
    class HeadphonesPage : public Page
    {
    public:
        explicit HeadphonesPage (Ctx& c) : Page (c, "HEADPHONES", "Your headphones (A1)", "A1 is what you hear: your own voice, apps and sounds. Pick your headphones and press TEST TONE.")
        {
            list.onPick = [this] (const String& n)
            {
                loopWarn = a1LoopWarning (ctx.det, n);   // the cable into Discord / a silent device as A1: refuse it
                if (loopWarn.isNotEmpty()) { list.setSelected (ctx.engine.devices.a1Out); repaint(); return; }
                ctx.engine.devices.a1Out = n; ctx.apply(); repaint();
            };
            addAndMakeVisible (list);
            litKey (tone, false);
            tone.setTooltip ("Plays a short chime on A1 - only you hear it, never Discord");
            tone.onClick = [this] { playTone(); };
            addAndMakeVisible (tone);
            wasapi.setTooltip ("Windows' own low-latency audio. Works with every device.");
            wasapi.onClick = [this] { setDriver ({}); };
            key (wasapi);
            addAndMakeVisible (wasapi);
            safe.setClickingTogglesState (true);
            key (safe, Theme::accent2);
            safe.setTooltip ("Bigger buffer and deeper bridges: a few ms more delay, no pops while gaming");
            safe.onClick = [this] { ctx.engine.devices.safeMode = safe.getToggleState(); ctx.apply(); };
            addAndMakeVisible (safe);
            tune.setTooltip ("Steps the buffer down while watching for dropouts, and keeps the lowest one that stays clean");
            tune.onClick = [this]
            {
                if (auto* h = ctx.hwOut()) if (h->onTuneBuffer) { h->onTuneBuffer(); return; }
                note = "The buffer finder isn't available yet - pick Gaming / safe, or try smaller buffers with BUFFER in HARDWARE OUT.";
                repaint();
            };
            addAndMakeVisible (tune);
            pairBox.setTooltip ("Which pair of your interface's outputs your headphones are on, by the driver's own names (e.g. Apollo HP outputs, Focusrite 3-4)");
            pairBox.onChange = [this] { pickPair (pairBox.getSelectedId() - 1); };
            addChildComponent (pairBox);
            panel.setTooltip ("Opens your interface's own control panel (buffer size, sample rate, routing)");
            panel.onClick = [this]
            {
                if (! openControlPanel (ctx.engine)) { note = "This driver has no control panel VoxDeck can open - use its own app (Console, Control Panel, Totalmix...)."; repaint(); }
            };
            addChildComponent (panel);
        }
        void enter() override
        {
            auto& d = ctx.engine.devices;
            // the buffer finder is a HARDWARE OUT feature: only offered when that panel has it
            auto* h = ctx.hwOut();
            tune.setEnabled (h != nullptr && h->onTuneBuffer != nullptr);
            if (! tune.isEnabled()) tune.setTooltip ("Not available in this version - use Gaming / safe, or BUFFER in HARDWARE OUT");
            asio.clear();
            for (auto& n : ctx.det.asio)
            {
                if (asio.size() >= 3) break;
                auto* b = asio.add (new TextButton ("ASIO: " + n));
                key (*b);
                b->setTooltip ("Your interface's own driver: lowest latency for mic + A1. Starts on the Gaming / safe buffer.");
                b->onClick = [this, n] { setDriver (n); };
                addAndMakeVisible (b);
            }
            if (d.a1Out.isEmpty() && ! Guide::dryRun)
            {
                d.a1Out = pick (ctx.det.outs, { "Speakers (3- AudioBox", "AudioBox", "Headphones", "Speakers (Realtek", "Speakers" });
                if (d.a1Out.isNotEmpty()) ctx.apply();
            }
            list.setItems (ctx.det.outs, d.a1Out.isNotEmpty() ? d.a1Out : pick (ctx.det.outs, { "Speakers (3- AudioBox", "AudioBox", "Headphones", "Speakers (Realtek", "Speakers" }));
            loopWarn = ctx.engine.isAsio() ? String() : a1LoopWarning (ctx.det, d.a1Out);   // a loop left over from an older setup
            refreshDriver();
            resized();
        }
        void layout (Rectangle<int> r) override
        {
            auto left = r.removeFromLeft (r.getWidth() * 52 / 100);
            list.setBounds (left.withTrimmedTop (24));
            r.removeFromLeft (28);
            r.removeFromTop (24);
            tone.setBounds (r.removeFromTop (46).removeFromLeft (jmin (220, r.getWidth())));
            r.removeFromTop (12);
            toneNote = r.removeFromTop (34);
            r.removeFromTop (30);
            wasapi.setBounds (r.removeFromTop (30).removeFromLeft (jmin (300, r.getWidth())));
            for (auto* b : asio) { r.removeFromTop (6); b->setBounds (r.removeFromTop (30).removeFromLeft (jmin (300, r.getWidth()))); }
            r.removeFromTop (10);
            pairCaption = {};
            if (ctx.engine.isAsio())
            {
                pairCaption = r.removeFromTop (18);
                pairBox.setBounds (r.removeFromTop (28));
                r.removeFromTop (8);
            }
            infoArea = {};
            if (ctx.engine.isAsio() && info.locked) { infoArea = r.removeFromTop (34); r.removeFromTop (4); }
            auto row = r.removeFromTop (30);
            safe.setBounds (row.removeFromLeft (jmin (200, row.getWidth() / 2))); row.removeFromLeft (8);
            tune.setBounds (row.removeFromLeft (jmin (230, row.getWidth())));
            if (ctx.engine.isAsio() && info.locked) { r.removeFromTop (6); panel.setBounds (r.removeFromTop (30).removeFromLeft (jmin (300, r.getWidth()))); }
            r.removeFromTop (10);
            noteArea = r;
        }
        void paintContent (Graphics& g, Rectangle<int> r) override
        {
            drawCaption (g, ctx.engine.isAsio() ? "A1 PLAYS ON THE ASIO DRIVER - CHOOSE THE OUTPUT PAIR ON THE RIGHT" : "HEADPHONES / SPEAKERS  (USB AND ONBOARD AUDIO USE WINDOWS AUDIO)", r.withHeight (18));
            if (! pairCaption.isEmpty()) drawCaption (g, "A1 OUTPUT PAIR", pairCaption);
            if (! infoArea.isEmpty())
            {
                Style::led (g, Rectangle<float> ((float) infoArea.getX(), (float) infoArea.getY() + 3.0f, 10.0f, 10.0f), Theme::accent2, 1.0f);
                drawBody (g, "Buffer " + String (info.buffer) + " samples (" + String (info.rate > 0 ? info.buffer * 1000.0 / info.rate : 0.0, 1) + " ms) at "
                             + String (info.rate / 1000.0, 1) + " kHz - set by your interface. Change it in the driver's control panel.",
                          infoArea.withTrimmedLeft (18), 2, 12.0f, Theme::accent2);
            }
            auto right = r.withTrimmedLeft (r.getWidth() * 52 / 100 + 28);
            drawCaption (g, "CHECK IT", right.withHeight (18));
            drawBody (g, toneText, toneNote, 2, 12.5f);
            drawCaption (g, "DRIVER & BUFFER", { right.getX(), wasapi.getY() - 22, right.getWidth(), 18 });
            String n = note;
            if (n.isEmpty())
                n = ctx.det.asio.isEmpty() ? String ("No ASIO driver found - Windows Audio (Low Latency) is the right choice.")
                                           : String ("ASIO gives the lowest delay for mic + A1. It starts on the Gaming / safe buffer; "
                                                     "go smaller once it's clean.");
            if (! ctx.problems.isEmpty()) n = ctx.problems.joinIntoString ("\n");
            if (loopWarn.isNotEmpty() && ! ctx.engine.isAsio()) n = loopWarn;
            const bool bad = ! ctx.problems.isEmpty() || (loopWarn.isNotEmpty() && ! ctx.engine.isAsio());
            drawBody (g, n, noteArea, 4, 12.5f, bad ? Theme::danger : Theme::dim.brighter (0.35f));
        }
    private:
        void setDriver (const String& asioName)
        {
            auto& d = ctx.engine.devices;
            if (asioName.isEmpty()) { d.type = "Windows Audio (Low Latency Mode)"; }
            else { d.type = "ASIO"; d.asioDriver = asioName; d.safeMode = true; }   // ASIO starts safe
            ctx.apply();
            refreshDriver();
        }
        void refreshDriver()
        {
            auto& d = ctx.engine.devices;
            wasapi.setToggleState (d.type != "ASIO", dontSendNotification);
            for (auto* b : asio) b->setToggleState (d.type == "ASIO" && b->getButtonText() == "ASIO: " + d.asioDriver, dontSendNotification);
            safe.setToggleState (d.safeMode, dontSendNotification);
            list.dimmed = ctx.engine.isAsio();
            list.repaint();
            info = driverInfo (ctx.engine);
            const bool isAsio = ctx.engine.isAsio();
            pairBox.setVisible (isAsio);
            panel.setVisible (isAsio && info.locked && controlPanelAvailable (ctx.engine));
            tune.setVisible (! (isAsio && info.locked));   // a locked buffer can't be searched: show what it is instead
            if (isAsio) fillPairs();
            resized();
            repaint();
        }
        void fillPairs()
        {
            pairs = channelChoices (ctx.engine, false, false);
            pairBox.clear (dontSendNotification);
            int sel = 0;
            for (int i = 0; i < (int) pairs.size(); ++i)
            {
                auto& c = pairs[(size_t) i];
                pairBox.addItem (String (c.first + 1) + "-" + String (c.first + 2) + "   " + c.label + (c.usable ? "" : "   (needs a newer VoxDeck engine)"), i + 1);
                pairBox.setItemEnabled (i + 1, c.usable);
                if (c.first == a1First) sel = i;
            }
            pairBox.setSelectedId (sel + 1, dontSendNotification);
        }
        void pickPair (int i)
        {
            if (i < 0 || i >= (int) pairs.size() || ! pairs[(size_t) i].usable) return;
            a1First = pairs[(size_t) i].first;
            if (AudioIfaceHooks::setA1Pair) AudioIfaceHooks::setA1Pair (ctx.engine, a1First);
            ctx.apply();
            repaint();
        }
        void playTone()
        {
            if (Guide::dryRun) return;
            auto f = File::getSpecialLocation (File::tempDirectory).getChildFile ("VoxDeck-test-tone.wav");
            if (! f.existsAsFile())
            {
                // a soft two-note chime at about -18 dBFS with fades, so it never startles
                const double sr = 48000.0; const int n = (int) (sr * 1.4);
                AudioBuffer<float> b (2, n);
                for (int i = 0; i < n; ++i)
                {
                    const double t = i / sr;
                    const double env = jmin (1.0, t / 0.02) * std::exp (-2.2 * t);
                    const double second = t > 0.35 ? std::exp (-2.2 * (t - 0.35)) * jmin (1.0, (t - 0.35) / 0.02) : 0.0;
                    const float v = (float) (0.12 * (env * std::sin (MathConstants<double>::twoPi * 660.0 * t) + second * std::sin (MathConstants<double>::twoPi * 880.0 * t)));
                    b.setSample (0, i, v); b.setSample (1, i, v);
                }
                WavAudioFormat wav;
                auto* os = new FileOutputStream (f);
                if (os->openedOk())
                {
                    std::unique_ptr<AudioFormatWriter> w (wav.createWriterFor (os, sr, 2, 16, {}, 0));
                    if (w != nullptr) w->writeFromAudioSampleBuffer (b, 0, n);
                    else delete os;
                }
                else delete os;
            }
            ctx.engine.soundboard.preview (f);
            toneText = "Playing on " + (ctx.engine.isAsio() ? ctx.engine.devices.asioDriver : ctx.engine.devices.a1Out)
                     + ". Nothing? Pick another device, or check its volume in Windows.";
            repaint();
        }
        DeviceList list;
        ComboBox pairBox;
        TextButton panel { "OPEN DRIVER CONTROL PANEL" };
        std::vector<Chan> pairs;
        int a1First = 0;
        DriverInfo info;
        Rectangle<int> pairCaption, infoArea;
        TextButton tone { "TEST TONE" }, wasapi { "WINDOWS AUDIO (LOW LATENCY)" }, safe { "GAMING / SAFE" }, tune { "FIND LOWEST SAFE BUFFER" };
        OwnedArray<TextButton> asio;
        String toneText { "You should hear a short two-note chime." }, note, loopWarn;
        Rectangle<int> toneNote, noteArea;
    };

    //==========================================================================
    // Download + install VB-CABLE, only after the user ticked consent and clicked the button.
    class CableInstaller : public Thread
    {
    public:
        CableInstaller() : Thread ("VoxDeck VB-CABLE setup") {}
        ~CableInstaller() override { stopThread (4000); }
        std::function<void (const String& status, bool finished, bool ok)> onStatus;   // called on the message thread

        void run() override
        {
            auto say = [this] (const String& s, bool fin = false, bool ok = false)
            {
                MessageManager::callAsync ([cb = onStatus, s, fin, ok] { if (cb) cb (s, fin, ok); });
            };
            say ("Finding the current driver pack on vb-audio.com...");
            StringArray urls;
            {
                const URL page ("https://vb-audio.com/Cable/");
                const auto html = page.readEntireTextStream();
                int at = 0;
                while ((at = html.indexOf (at, "VBCABLE_Driver_Pack")) >= 0)
                {
                    const int start = html.substring (0, at).lastIndexOfChar ('"') + 1;
                    const int end = html.indexOfChar (at, '"');
                    auto u = html.substring (start, end).trim();
                    if (u.startsWith ("/")) u = "https://vb-audio.com" + u;
                    if (isOfficial (u) && u.endsWithIgnoreCase (".zip")) urls.addIfNotAlreadyThere (u);
                    at += 10;
                }
            }
            for (auto* u : { "https://download.vb-audio.com/Download_CABLE/VBCABLE_Driver_Pack45.zip",
                             "https://download.vb-audio.com/Download_CABLE/VBCABLE_Driver_Pack43.zip" })
                urls.addIfNotAlreadyThere (u);

            auto work = File::getSpecialLocation (File::tempDirectory).getChildFile ("VoxDeck-VBCABLE");
            work.deleteRecursively();
            work.createDirectory();
            const auto zip = work.getChildFile ("VBCABLE_Driver_Pack.zip");
            bool got = false;
            for (auto& u : urls)
            {
                if (threadShouldExit()) return;
                say ("Downloading " + URL (u).getFileName() + " from vb-audio.com...");
                int status = 0;
                auto in = URL (u).createInputStream (URL::InputStreamOptions (URL::ParameterHandling::inAddress)
                                                       .withConnectionTimeoutMs (20000).withNumRedirectsToFollow (5).withStatusCode (&status));
                if (in == nullptr || status != 200) continue;
                zip.deleteFile();
                FileOutputStream os (zip);
                if (! os.openedOk()) break;
                const auto total = in->getTotalLength();
                HeapBlock<char> buf (65536);
                int64 done = 0; int lastPct = -1;
                while (! in->isExhausted() && ! threadShouldExit())
                {
                    const int n = in->read (buf, 65536);
                    if (n <= 0) break;
                    os.write (buf, (size_t) n);
                    done += n;
                    const int pct = total > 0 ? (int) (done * 100 / total) : -1;
                    if (pct != lastPct && pct >= 0 && pct % 10 == 0) { lastPct = pct; say ("Downloading... " + String (pct) + "%"); }
                }
                os.flush();
                got = done > 100000 && (total <= 0 || done == total);
                if (got) break;
            }
            if (threadShouldExit()) return;
            if (! got) { say ("Couldn't download VB-CABLE. Check the internet connection, or get it yourself from vb-audio.com/Cable.", true, false); return; }

            say ("Extracting...");
            ZipFile zf (zip);
            auto dir = work.getChildFile ("pack");
            if (zf.getNumEntries() == 0 || zf.uncompressTo (dir, true).failed()) { say ("The download wasn't a valid driver pack. Get it from vb-audio.com/Cable instead.", true, false); return; }
            File setup;
            for (const auto& e : RangedDirectoryIterator (dir, true, "VBCABLE_Setup_x64.exe", File::findFiles)) { setup = e.getFile(); break; }
            if (! setup.existsAsFile()) { say ("The driver pack has no 64-bit setup. Get it from vb-audio.com/Cable instead.", true, false); return; }
            if (! isValidlySigned (setup)) { say ("The setup isn't properly signed, so VoxDeck won't run it. Get VB-CABLE from vb-audio.com/Cable instead.", true, false); return; }

            say ("Windows will ask for permission. In the VB-CABLE window, click \"Install Driver\", then close it.");
            const int code = runElevatedAndWait (setup, *this);
            if (code == -2) return;
            if (code == -1) { say ("The setup didn't start (permission refused?). You can try again.", true, false); return; }
            say ("Setup finished - looking for the new devices...", true, true);
        }

        static bool isOfficial (const String& u)
        {
            return u.startsWith ("https://vb-audio.com/") || u.startsWith ("https://download.vb-audio.com/") || u.startsWith ("https://www.vb-audio.com/");
        }
    };

    class CablePage : public Page
    {
    public:
        explicit CablePage (Ctx& c) : Page (c, "VIRTUAL MIC", "Your virtual mic", "Discord, OBS and games can only listen to a microphone. VoxDeck plays your mix into a virtual cable, and they pick its other end as their mic.")
        {
            consent.setButtonText ("I agree: download the official VB-CABLE driver pack from vb-audio.com and run its 64-bit setup. Windows will ask for permission.");
            consent.onClick = [this] { install.setEnabled (consent.getToggleState() && installer == nullptr); };
            consent.setTooltip ("Nothing is downloaded or installed unless you tick this and click the button");
            addAndMakeVisible (consent);
            litKey (install);
            install.setEnabled (false);
            install.setTooltip ("Downloads VBCABLE_Driver_Pack from vb-audio.com over HTTPS, checks its signature, runs VBCABLE_Setup_x64.exe and re-scans");
            install.onClick = [this] { startInstall(); };
            addAndMakeVisible (install);
            site.setTooltip ("Open vb-audio.com/Cable in your browser to install it yourself");
            site.onClick = [] { URL ("https://vb-audio.com/Cable/").launchInDefaultBrowser(); };
            addAndMakeVisible (site);
            rescan.setTooltip ("Look for VB-CABLE and the Steam mic again");
            rescan.onClick = [this] { ctx.wiz.redetect(); };
            addAndMakeVisible (rescan);
            for (auto* t : { &b1, &b2 }) { t->setClickingTogglesState (true); addAndMakeVisible (t); }
            key (b1); key (b2, Theme::accent2);
            b1.setTooltip ("B1 plays into CABLE Input; Discord / OBS pick CABLE Output as the mic");
            b2.setTooltip ("B2 plays into the Steam Streaming Microphone (trimmed -30 dB - that cable adds +30 dB)");
            addChildComponent (b1Chip); addChildComponent (b2Chip);
        }
        ~CablePage() override { installer.reset(); }
        void enter() override
        {
            const bool have = ctx.det.cableIn.isNotEmpty();
            for (auto* comp : std::initializer_list<Component*> { &consent, &install, &site }) comp->setVisible (! have);
            for (auto* comp : std::initializer_list<Component*> { &b1, &b2, &b1Chip, &b2Chip }) comp->setVisible (have);
            auto& d = ctx.engine.devices;
            b1.setToggleState (have && (d.b1Out.isEmpty() || d.b1Out == ctx.det.cableIn), dontSendNotification);
            b2.setEnabled (ctx.det.steamOut.isNotEmpty());
            b2.setToggleState (ctx.det.steamOut.isNotEmpty() && (d.b2Out.isEmpty() || d.b2Out == ctx.det.steamOut), dontSendNotification);
            b1.setButtonText ("B1 -> " + (have ? ctx.det.cableIn : String ("CABLE Input")));
            b2.setButtonText ("B2 -> " + (ctx.det.steamOut.isNotEmpty() ? ctx.det.steamOut : String ("Steam Streaming Microphone (not found)")));
            b1Chip.set ("Discord / OBS pick", ctx.det.cableOut);
            b2Chip.set ("Games / Chrome pick", ctx.det.steamMic);
            install.setEnabled (consent.getToggleState() && installer == nullptr);
            resized();
            repaint();
        }
        void commit() override
        {
            if (ctx.det.cableIn.isEmpty()) return;
            auto& d = ctx.engine.devices;
            const auto ob1 = d.b1Out, ob2 = d.b2Out;
            if (b1.getToggleState()) d.b1Out = ctx.det.cableIn;
            if (b2.getToggleState() && ctx.det.steamOut.isNotEmpty()) d.b2Out = ctx.det.steamOut;
            if (d.b1Out != ob1 || d.b2Out != ob2) ctx.apply();
        }
        void layout (Rectangle<int> r) override
        {
            auto card = r.removeFromTop (118);
            rescan.setBounds (card.getRight() - 110, card.getY() + 12, 96, 26);
            r.removeFromTop (18);
            if (ctx.det.cableIn.isEmpty())
            {
                consent.setBounds (r.removeFromTop (44).withTrimmedRight (r.getWidth() / 6));
                r.removeFromTop (12);
                auto row = r.removeFromTop (40);
                install.setBounds (row.removeFromLeft (jmin (440, row.getWidth() * 2 / 3))); row.removeFromLeft (10);
                site.setBounds (row.removeFromLeft (180));
                r.removeFromTop (12);
                statusArea = r.removeFromTop (44);
                finePrint = r;
            }
            else
            {
                r.removeFromTop (22);
                auto row = r.removeFromTop (34);
                const int half = (row.getWidth() - 20) / 2;
                b1.setBounds (row.removeFromLeft (half)); row.removeFromLeft (20); b2.setBounds (row);
                r.removeFromTop (10);
                auto chips = r.removeFromTop (50);
                b1Chip.setBounds (chips.removeFromLeft (half)); chips.removeFromLeft (20); b2Chip.setBounds (chips);
                r.removeFromTop (8);
                finePrint = r;
            }
        }
        void paintContent (Graphics& g, Rectangle<int> r) override
        {
            auto& det = ctx.det;
            auto card = r.removeFromTop (118);
            if (det.cableIn.isNotEmpty())
            {
                drawStatus (g, card.withTrimmedRight (120), true, "VB-CABLE is installed",
                            "VoxDeck plays B1 into \"" + det.cableIn + "\". In Discord (and OBS) choose \"" + det.cableOut + "\" as the input device. "
                            + (det.steamOut.isNotEmpty() ? String ("The Steam Streaming Microphone is here too, so games can get their own mix on B2.")
                                                         : String ("No Steam Streaming Microphone - B2 stays off (install Steam if you want a separate game mic).")));
                drawCaption (g, "ROUTE THE MIC BUSES", { r.getX(), r.getY() + 18, r.getWidth(), 18 });
                drawBody (g, "B1 carries your voice with FX plus anything you send to it (sounds, music) - Discord hears B1. B2 is a second mix for games and Chrome, "
                             "so you can keep the game's own sound out of it. Change either one later by clicking the device in the MASTER SECTION.",
                          finePrint, 4, 12.5f);
            }
            else
            {
                drawStatus (g, card.withTrimmedRight (120), false, "VB-CABLE isn't installed",
                            "VB-CABLE is a free virtual audio cable by VB-Audio. VoxDeck plays your voice into \"CABLE Input\", and Discord listens to \"CABLE Output\" "
                            "like a normal microphone. Without it Discord can't hear VoxDeck.");
                g.setColour (status.startsWith ("!") ? Theme::danger : Theme::accent);
                g.setFont (Style::font (13.5f, true));
                g.drawFittedText (status.trimCharactersAtStart ("!"), statusArea, Justification::centredLeft, 2);
                drawBody (g, "VB-CABLE is donationware from VB-Audio Software (vb-audio.com). VoxDeck doesn't include any of its files: it's downloaded straight from "
                             "vb-audio.com over HTTPS, and the setup only runs if it's validly signed. Windows may want a restart afterwards. "
                             "Prefer to do it yourself? Use OPEN VB-AUDIO.COM, install, then press RE-SCAN.",
                          finePrint, 4, 12.0f);
            }
        }
    private:
        void startInstall()
        {
            if (Guide::dryRun || ! consent.getToggleState() || installer != nullptr) return;
            install.setEnabled (false);
            installer = std::make_unique<CableInstaller>();
            Component::SafePointer<CablePage> sp (this);
            installer->onStatus = [sp] (const String& s, bool finished, bool ok)
            {
                if (sp == nullptr) return;
                sp->status = (finished && ! ok ? "!" : "") + s;
                sp->repaint();
                if (finished)
                {
                    sp->installer.reset();
                    sp->install.setEnabled (sp->consent.getToggleState());
                    if (ok) Timer::callAfterDelay (1500, [sp] { if (sp != nullptr) sp->ctx.wiz.redetect(); });
                }
            };
            installer->startThread();
        }
        ToggleButton consent;
        TextButton install { "DOWNLOAD & INSTALL VB-CABLE (FREE, VB-AUDIO.COM)" }, site { "OPEN VB-AUDIO.COM" }, rescan { "RE-SCAN" };
        TextButton b1, b2;
        Chip b1Chip, b2Chip;
        std::unique_ptr<CableInstaller> installer;
        String status;
        Rectangle<int> statusArea, finePrint;
    };

    //==========================================================================
    class ChannelsPage : public Page
    {
    public:
        explicit ChannelsPage (Ctx& c) : Page (c, "CHANNELS", "App channels", "Give the apps you care about their own fader (APP 1-3), so you can turn the game down, or keep music out of Discord.")
        {
            const char* names[] = { "PICK APPS", "USE MY VOICEMEETER CHANNELS", "KEEP THEM AS THEY ARE" };
            const char* tips[] = { "Choose up to three running apps; each gets an APP strip", "APP strips capture Voicemeeter's VAIO / AUX / VAIO3 inputs (DESKTOP, DISCORD, SPOTIFY)", "Don't change the APP strips" };
            for (int i = 0; i < 3; ++i)
            {
                auto* b = modes.add (new TextButton (names[i]));
                key (*b);
                b->setTooltip (tips[i]);
                b->onClick = [this, i] { setMode (i); };
                addAndMakeVisible (b);
            }
            refresh.setTooltip ("Look for apps playing audio again (start the game / Spotify first)");
            refresh.onClick = [this] { scanApps(); };
            addAndMakeVisible (refresh);
            mixer.setTooltip ("Open Windows' volume mixer, where each app's output device is set");
            mixer.onClick = [] { Process::openDocument ("ms-settings:apps-volume", {}); };
            addAndMakeVisible (mixer);
        }
        void enter() override
        {
            scanApps();
            const bool vm = ! ctx.det.voicemeeter.isEmpty();
            modes[1]->setEnabled (vm);
            if (mode < 0)
            {
                // Voicemeeter users keep what they have (or get its channels on older Windows). Everyone else picks apps -
                // Discord and Spotify come ticked, and nothing ticked still gives DESKTOP / DISCORD / SPOTIFY that work.
                // Running setup again with strips that already work: keep them.
                if (vm) setMode (perAppOk ? 2 : 1);
                else setMode (perAppOk && Guide::wizardDone() && ! anyMissingDevice() ? 2 : 0);
            }
            else setMode (mode == 1 && ! vm ? 0 : mode);
        }
        void commit() override
        {
            auto& d = ctx.engine.devices;
            if (mode == 1)
            {
                struct VM { const char* label; const char* match; };
                const VM vm[] = { { "DESKTOP", "VAIO3" }, { "DISCORD", "AUX" }, { "SPOTIFY", "VoiceMeeter Input" } };
                for (int a = 0; a < NumApps; ++a)
                {
                    String dev;
                    for (auto& n : ctx.det.voicemeeter) if (n.containsIgnoreCase (vm[a].match)) { dev = n; break; }
                    if (a == 2 && dev.isEmpty()) for (auto& n : ctx.det.voicemeeter) if (! n.containsIgnoreCase ("AUX") && ! n.containsIgnoreCase ("VAIO3")) { dev = n; break; }
                    d.apps[a].label = vm[a].label;
                    d.apps[a].device = dev;
                    d.apps[a].targets.clear();
                    ctx.engine.setAppSourceType (a, AppCap::SourceDevice);   // back from per-app capture: A1 on again (else it'd be silent)
                    d.apps[a].on = dev.isNotEmpty();
                    ctx.engine.strips[StripApp1 + a].label = vm[a].label;
                    if (a == 1) ctx.engine.strips[StripApp1 + a].route[BusB1] = false;   // the DISCORD channel never goes back to Discord
                }
                ctx.apply();
            }
            else if (mode == 0)
            {
                StringArray exes, names;
                tickedApps (exes, names);
                if (perAppOk)
                {
                    // ticked apps on their own strips; whatever is left gets the standard trio (all of it when nothing is ticked)
                    if (! Guide::dryRun)
                    {
                        const auto before = appsState();
                        Guide::applyAppPlan (ctx.engine, Guide::planAppStrips (exes, names));
                        if (appsState() != before) ctx.apply();
                    }
                }
                else
                {
                    // older Windows, no per-app capture: name the strips after the apps; each keeps capturing its playback device
                    for (int a = 0; a < exes.size() && a < NumApps; ++a)
                    {
                        const auto label = names[a].toUpperCase().substring (0, 10);
                        d.apps[a].label = label;
                        ctx.engine.strips[StripApp1 + a].label = label;
                        if (Guide::isDiscordExe (exes[a])) ctx.engine.strips[StripApp1 + a].route[BusB1] = false;   // friends would hear themselves
                    }
                    if (! exes.isEmpty()) ctx.apply();
                }
            }
            Guide::refreshMixer (ctx.mc);
        }
        void layout (Rectangle<int> r) override
        {
            auto row = r.removeFromTop (32);
            const int w = (row.getWidth() - 2 * 8) / 3;
            for (auto* b : modes) { b->setBounds (row.removeFromLeft (w)); row.removeFromLeft (8); }
            r.removeFromTop (16);
            auto bottom = r.removeFromBottom (36);
            mixer.setBounds (bottom.removeFromRight (230).withHeight (30).translated (0, 4));
            refresh.setBounds (bottom.removeFromRight (100).withHeight (30).translated (-10, 4));
            listArea = r.reduced (0, 4);
            auto grid = listArea.reduced (12, 0).withTrimmedTop (32).withTrimmedBottom (60);   // the plan + note go under it
            const int cols = 2, rowH = 32;
            for (int i = 0; i < checks.size(); ++i)
            {
                const int cx = i % cols, cy = i / cols;
                checks[i]->setBounds (grid.getX() + cx * (grid.getWidth() / cols), grid.getY() + cy * rowH, grid.getWidth() / cols - 12, rowH - 4);
                checks[i]->setVisible (mode == 0 && grid.getY() + (cy + 1) * rowH <= grid.getBottom());
            }
        }
        void paintContent (Graphics& g, Rectangle<int> r) override
        {
            Style::well (g, listArea.toFloat(), 6.0f);
            auto in = listArea.reduced (14, 8);
            if (mode == 0)
            {
                drawCaption (g, apps.empty() ? "NO APPS ARE PLAYING AUDIO RIGHT NOW" : perAppOk ? "YOUR APPS  (TICK UP TO 3)" : "APPS PLAYING AUDIO  (TICK UP TO 3)", in.removeFromTop (20));
                if (apps.empty())
                    drawBody (g, "Start the game, browser or music app, play something, then press REFRESH.", in.withTrimmedTop (8), 2);
                auto foot = listArea.reduced (14, 8).removeFromBottom (48);
                if (perAppOk)
                {
                    // say exactly what NEXT will do, in plain words
                    StringArray exes, names;
                    tickedApps (exes, names);
                    const auto plan = Guide::describeAppPlan (Guide::planAppStrips (exes, names));
                    g.setColour (Theme::accent);
                    g.setFont (Style::font (13.0f, true));
                    g.drawFittedText ((exes.isEmpty() ? "Nothing picked: VoxDeck will use " : "VoxDeck will use ") + plan, foot.removeFromTop (20), Justification::centredLeft, 1, 0.8f);
                    drawBody (g, "Each strip captures its app straight from the app - nothing to change in Windows. The apps still play to your headphones, "
                                 "and the Discord strip never goes back to Discord (B1).", foot, 2, 12.0f);
                }
                else
                    drawBody (g, String ("Per-app capture needs Windows 10 version 2004 or newer")
                                 + (ctx.det.voicemeeter.isEmpty() ? String (", and Voicemeeter isn't installed. ") : String (". "))
                                 + "So each ticked app only names an APP strip: in Windows' volume mixer, set that app's output to the strip's device "
                                   "(click the strip's source to see it). Without that the strip stays silent.", foot, 3, 12.0f);
            }
            else if (mode == 1)
            {
                drawCaption (g, "APP STRIPS WILL CAPTURE", in.removeFromTop (20));
                in.removeFromTop (6);
                struct VM { const char* label; const char* match; };
                const VM vm[] = { { "DESKTOP", "VAIO3" }, { "DISCORD", "AUX" }, { "SPOTIFY", "VoiceMeeter Input" } };
                for (auto& v : vm)
                {
                    String dev;
                    for (auto& n : ctx.det.voicemeeter) if (n.containsIgnoreCase (v.match)) { dev = n; break; }
                    auto line = in.removeFromTop (30);
                    g.setColour (Theme::accent);
                    g.setFont (Style::font (14.0f, true));
                    g.drawText (v.label, line.removeFromLeft (110), Justification::centredLeft);
                    g.setColour (Theme::text);
                    g.setFont (Style::font (13.5f));
                    g.drawText (dev.isNotEmpty() ? "<-  " + dev : String ("<-  (not installed)"), line, Justification::centredLeft);
                }
                in.removeFromTop (8);
                drawBody (g, "Point apps at those Voicemeeter inputs in Windows' volume mixer, like you did with Voicemeeter.", in, 2, 12.5f);
            }
            else
            {
                drawCaption (g, "APP STRIPS STAY AS THEY ARE", in.removeFromTop (20));
                in.removeFromTop (6);
                for (int a = 0; a < NumApps; ++a)
                {
                    auto& ap = ctx.engine.devices.apps[a];
                    auto line = in.removeFromTop (28);
                    g.setColour (Theme::accent);
                    g.setFont (Style::font (14.0f, true));
                    g.drawText (ap.label, line.removeFromLeft (110), Justification::centredLeft);
                    // what the strip really captures (per-app sources too), and whether that device still exists
                    const bool missing = ap.on && ap.sourceType == AppCap::SourceDevice && ap.device.isNotEmpty() && ! ctx.det.outs.contains (ap.device);
                    g.setColour (missing ? Theme::danger : Theme::text);
                    g.setFont (Style::font (13.5f));
                    g.drawText (! ap.on ? String ("off") : ctx.engine.appSourceLine (a) + (missing ? "   (not installed - silent)" : ""), line, Justification::centredLeft);
                }
            }
        }
    private:
        void setMode (int m)
        {
            mode = m;
            for (int i = 0; i < modes.size(); ++i) modes[i]->setToggleState (i == m, dontSendNotification);
            refresh.setVisible (m == 0);
            resized();
            repaint();
        }
        static bool isKnownApp (const String& exe) { return Guide::isDiscordExe (exe) || exe.equalsIgnoreCase ("Spotify.exe"); }
        void scanApps()
        {
            StringArray ticked, unticked;   // keep the user's ticks across REFRESH
            for (int i = 0; i < checks.size() && i < (int) apps.size(); ++i)
                (checks[i]->getToggleState() ? ticked : unticked).add (apps[(size_t) i].exe);
            apps = AppSourceHooks::listApps ? AppSourceHooks::listApps() : listAudioSessions();
            if (apps.empty()) apps = listAudioSessions();   // older Windows: the per-app list is empty
            if (perAppOk)
            {
                // Discord and Spotify first, and listed even when they aren't playing (per-app capture finds them once they start)
                std::stable_partition (apps.begin(), apps.end(), [] (const AppSourceHooks::App& a) { return isKnownApp (a.exe); });
                bool haveDiscord = false, haveSpotify = false;
                for (auto& a : apps) { haveDiscord = haveDiscord || Guide::isDiscordExe (a.exe); haveSpotify = haveSpotify || a.exe.equalsIgnoreCase ("Spotify.exe"); }
                if (! haveSpotify && spotifyInstalled()) { AppSourceHooks::App s; s.name = "Spotify"; s.exe = "Spotify.exe"; apps.insert (apps.begin(), s); }
                if (! haveDiscord && discordInstalled()) { AppSourceHooks::App s; s.name = "Discord"; s.exe = "Discord.exe"; apps.insert (apps.begin(), s); }
            }
            // no Voicemeeter: Discord and Spotify come ticked the first time (the same strips you get with nothing ticked)
            const bool preTick = ! preTicked && perAppOk && ctx.det.voicemeeter.isEmpty();
            checks.clear();
            for (size_t i = 0; i < apps.size() && i < 12; ++i)
            {
                auto* t = checks.add (new ToggleButton (apps[i].name + (apps[i].active ? "   (playing)" : "")));
                t->setTooltip (apps[i].exe);
                int on = 0; for (auto* c : checks) on += c->getToggleState() ? 1 : 0;
                const bool want = ticked.contains (apps[i].exe, true) || (preTick && isKnownApp (apps[i].exe) && ! unticked.contains (apps[i].exe, true));
                if (want && on < NumApps) t->setToggleState (true, dontSendNotification);
                t->onClick = [this, t]
                {
                    int n = 0; for (auto* c : checks) n += c->getToggleState() ? 1 : 0;
                    if (n > NumApps) t->setToggleState (false, dontSendNotification);   // three APP strips
                    repaint();   // the plan line under the list
                };
                addChildComponent (t);
            }
            if (preTick) preTicked = true;
            resized();
            repaint();
        }
        void tickedApps (StringArray& exes, StringArray& names) const
        {
            for (int i = 0; i < checks.size() && i < (int) apps.size(); ++i)
                if (checks[i]->getToggleState()) { exes.add (apps[(size_t) i].exe); names.add (apps[(size_t) i].name); }
        }
        // a strip on a playback device that isn't there (Voicemeeter's, without Voicemeeter): silent
        bool anyMissingDevice() const
        {
            for (auto& ap : ctx.engine.devices.apps)
                if (ap.on && ap.sourceType == AppCap::SourceDevice && ap.device.isNotEmpty() && ! ctx.det.outs.contains (ap.device)) return true;
            return false;
        }
        String appsState() const   // what commit() could change, to skip re-opening the devices when nothing did
        {
            String s;
            for (int a = 0; a < NumApps; ++a)
            {
                const auto& ap = ctx.engine.devices.apps[a];
                const auto& st = ctx.engine.strips[StripApp1 + a];
                s << ap.label << "|" << ap.device << "|" << (ap.on ? 1 : 0) << "|" << ap.sourceType << "|";
                for (auto& t : ap.targets) s << t.exe << "," << t.path << ";";
                s << "|" << (st.route[BusA1].load() ? 1 : 0) << (st.route[BusB1].load() ? 1 : 0) << "\n";
            }
            return s;
        }
        OwnedArray<TextButton> modes;
        OwnedArray<ToggleButton> checks;
        std::vector<AppSourceHooks::App> apps;
        TextButton refresh { "REFRESH" }, mixer { "OPEN WINDOWS VOLUME MIXER" };
        int mode = -1;
        bool preTicked = false;
        const bool perAppOk = AppCap::isSupported();   // per-app capture (Windows 10 2004+)
        Rectangle<int> listArea;
    };

    //==========================================================================
    // Discord / OBS / games: illustrated cards with the exact device names
    class AppCard : public Component
    {
    public:
        enum Icon { Chat, Record, Gamepad };
        AppCard (Icon i, const String& t, const String& w) : icon (i), title (t), where (w)
        {
            for (auto* c : { &a, &b }) addAndMakeVisible (c);
        }
        void paint (Graphics& g) override
        {
            auto r = getLocalBounds().toFloat();
            Style::surface (g, r.reduced (2.0f), 8.0f, Theme::panel2.darker (0.15f), true);
            auto in = getLocalBounds().reduced (16, 14);
            auto head = in.removeFromTop (48);
            drawIcon (g, head.removeFromLeft (48).toFloat());
            head.removeFromLeft (12);
            g.setColour (Theme::text);
            g.setFont (Style::display (19.0f));
            g.drawText (title, head.removeFromTop (26), Justification::bottomLeft);
            g.setColour (Theme::dim);
            g.setFont (Style::font (12.0f));
            g.drawFittedText (where, head, Justification::topLeft, 1, 0.8f);
            int tipTop = (b.isVisible() ? b.getBottom() : a.getBottom()) + 12;
            if (warn.isNotEmpty())   // a red LED + bold line: the one setting that makes a loop
            {
                const int h = warnLines * 16 + 2;
                auto wr = Rectangle<int> (in.getX(), tipTop, in.getWidth(), h);
                Style::led (g, wr.removeFromLeft (12).withHeight (12).translated (0, 2).toFloat(), Theme::danger, 1.0f);
                wr.removeFromLeft (8);
                g.setColour (Theme::danger);
                g.setFont (Style::font (12.0f, true));
                g.drawFittedText (warn, wr, Justification::topLeft, warnLines, 1.0f);
                tipTop += h + 8;
            }
            drawBody (g, tip, { in.getX(), tipTop, in.getWidth(), getHeight() - tipTop - 12 }, 4, 12.0f);
        }
        void resized() override
        {
            auto in = getLocalBounds().reduced (16, 14).withTrimmedTop (56);
            a.setBounds (in.removeFromTop (46)); in.removeFromTop (8);
            b.setBounds (in.removeFromTop (46));
        }
        Chip a, b;
        String tip, warn;
        int warnLines = 2;
    private:
        void drawIcon (Graphics& g, Rectangle<float> r)
        {
            Style::well (g, r, 8.0f);
            auto c = r.reduced (10.0f);
            g.setColour (Theme::accent);
            if (icon == Chat)
            {
                Path p;
                p.addRoundedRectangle (c.getX(), c.getY() + 2.0f, c.getWidth(), c.getHeight() * 0.68f, 5.0f);
                p.addTriangle (c.getX() + 7.0f, c.getY() + c.getHeight() * 0.66f, c.getX() + 16.0f, c.getY() + c.getHeight() * 0.66f, c.getX() + 6.0f, c.getBottom());
                g.fillPath (p);
                g.setColour (Theme::well);
                for (int i = 0; i < 3; ++i) g.fillEllipse (c.getX() + c.getWidth() * (0.25f + 0.25f * i) - 2.5f, c.getY() + c.getHeight() * 0.36f - 0.5f, 5.0f, 5.0f);
            }
            else if (icon == Record)
            {
                g.drawEllipse (c.reduced (1.0f), 2.5f);
                g.setColour (Theme::danger);
                g.fillEllipse (c.reduced (c.getWidth() * 0.27f));
            }
            else
            {
                Path p;
                auto body = c.withTrimmedTop (c.getHeight() * 0.18f).withTrimmedBottom (c.getHeight() * 0.12f);
                p.addRoundedRectangle (body, body.getHeight() * 0.42f);
                g.fillPath (p);
                g.setColour (Theme::well);
                const float cx = body.getX() + body.getWidth() * 0.28f, cy = body.getCentreY(), s = body.getHeight() * 0.16f;
                g.fillRect (cx - s * 1.6f, cy - s * 0.5f, s * 3.2f, s);
                g.fillRect (cx - s * 0.5f, cy - s * 1.6f, s, s * 3.2f);
                const float bx = body.getX() + body.getWidth() * 0.72f;
                g.fillEllipse (bx - s * 1.6f, cy - s * 0.6f, s * 1.2f, s * 1.2f);
                g.fillEllipse (bx + s * 0.4f, cy - s * 0.6f, s * 1.2f, s * 1.2f);
            }
        }
        Icon icon;
        String title, where;
    };

    class AppsPage : public Page
    {
    public:
        explicit AppsPage (Ctx& c) : Page (c, "DISCORD & GAMES", "Discord, OBS and games", "Tell each app which mic to use. The names have to match exactly - use COPY and paste, or pick the same name from the list.")
        {
            for (auto* k : { &discord, &obs, &games }) addAndMakeVisible (k);
            defMic.setTooltip ("Opens Windows' Sound control panel on the Recording tab");
            defMic.onClick = [] { File::getSpecialLocation (File::windowsSystemDirectory).getChildFile ("control.exe").startAsProcess ("mmsys.cpl,,1"); };
            addAndMakeVisible (defMic);
        }
        void enter() override
        {
            auto& det = ctx.det;
            const auto cable = det.cableOut.isNotEmpty() ? det.cableOut : String ("CABLE Output (VB-Audio Virtual Cable)");
            const auto& d = ctx.engine.devices;
            // Input = the cable's far end, always spelled out (even before VB-CABLE is installed, so you know what to look for)
            discord.a.set (det.cableIn.isNotEmpty() ? "Input device" : "Input device (install VB-CABLE first)", cable);
            // Output = what you hear: A1 when it's a Windows device, otherwise your headphones as Windows' default
            const bool defaultIsCable = det.defaultOut.containsIgnoreCase ("CABLE Input");
            const bool a1IsWindows = ! ctx.engine.isAsio() && d.a1Out.isNotEmpty() && ! isVirtual (d.a1Out);
            discord.b.set ("Output device (what you hear Discord on)",
                           a1IsWindows ? d.a1Out : defaultIsCable ? String ("your headphones (pick them by name)") : String ("your headphones (Default)"));
            discord.b.copy.setEnabled (a1IsWindows);   // only a real device name is worth copying
            discord.warn = "NOT CABLE Input - if Discord's Output is CABLE, your friends hear themselves.";
            discord.warnLines = 2;
            if (defaultIsCable)
            {
                discord.warn << "\nWindows' default output is CABLE Input right now, so everything you hear goes to Discord: "
                                "make your headphones the default in Windows' Sound settings.";
                discord.warnLines = 5;
            }
            discord.tip = "Then turn Discord's own noise suppression and echo cancellation off if your FX chain already cleans your voice.";
            obs.a.set ("Mic/Auxiliary Audio", det.cableIn.isNotEmpty() ? cable : String());
            obs.b.setVisible (false);
            obs.tip = "Or add an Audio Input Capture source with that device. To record what you hear too, add Desktop Audio.";
            const bool steam = det.steamMic.isNotEmpty();
            games.a.set ("Microphone", steam ? det.steamMic : (det.cableIn.isNotEmpty() ? cable : String()));
            games.b.set ("Or, without B2", steam && det.cableIn.isNotEmpty() ? cable : String());
            games.b.setVisible (steam && det.cableIn.isNotEmpty());
            games.tip = steam ? "Games get B2, a separate mix - so the game's own sound doesn't echo back into it. Chrome: chrome://settings/content/microphone."
                              : "Install Steam to get a separate game mic (B2). Chrome: chrome://settings/content/microphone.";
            for (auto* k : { &discord, &obs, &games }) { k->resized(); k->repaint(); }
        }
        void layout (Rectangle<int> r) override
        {
            auto bottom = r.removeFromBottom (78);
            const int w = (r.getWidth() - 2 * 14) / 3;
            for (auto* k : { &discord, &obs, &games }) { k->setBounds (r.removeFromLeft (w)); r.removeFromLeft (14); }
            bottom.removeFromTop (30);
            defMic.setBounds (bottom.removeFromLeft (jmin (400, bottom.getWidth() / 2)).withHeight (34));
            defNote = bottom.withTrimmedLeft (16);
        }
        void paintContent (Graphics& g, Rectangle<int> r) override
        {
            drawCaption (g, "OPTIONAL: APPS THAT ONLY USE THE WINDOWS DEFAULT MIC", { r.getX(), defMic.getY() - 24, r.getWidth(), 18 });
            drawBody (g, "Opens Windows' Sound control panel on the Recording tab: select \"CABLE Output\" and click Set Default. "
                         "Most apps have their own mic setting, so you rarely need this.", defNote, 3, 12.0f);
        }
    private:
        AppCard discord { AppCard::Chat, "Discord", "User Settings > Voice & Video" },
                obs { AppCard::Record, "OBS Studio", "Settings > Audio > Global Audio Devices" },
                games { AppCard::Gamepad, "Games & Chrome", "The game's voice chat / audio settings" };
        TextButton defMic { "SET WINDOWS DEFAULT MIC TO CABLE OUTPUT..." };
        Rectangle<int> defNote;
    };

    //==========================================================================
    class LookPage : public Page
    {
    public:
        explicit LookPage (Ctx& c) : Page (c, "LOOK & STARTUP", "Look and startup", "How VoxDeck starts and behaves. These are all in the menu too.")
        {
            const char* titles[] = { "Start VoxDeck with Windows", "Minimise to the tray", "Show the intro on startup", "Reduce animations" };
            const char* descs[] = { "Starts hidden in the tray when you log in, so Discord always has your mic.",
                                    "The minimise key hides VoxDeck to the tray; the audio keeps running. Click the tray icon to bring it back.",
                                    "The short animated logo while VoxDeck loads. Click or press a key to skip it.",
                                    "No slides, fades or glows - snappier on slow PCs." };
            for (int i = 0; i < 4; ++i)
            {
                auto* t = toggles.add (new ToggleButton (titles[i]));
                t->setTooltip (descs[i]);
                t->onClick = [this, i] { apply (i); };
                addAndMakeVisible (t);
                this->descs.add (descs[i]);
            }
        }
        void enter() override
        {
            auto& e = ctx.engine;
            toggles[0]->setToggleState (WindowsRegistry::valueExists (kRunKey), dontSendNotification);
            toggles[1]->setToggleState (e.minimiseToTray, dontSendNotification);
            toggles[2]->setToggleState (e.showIntro, dontSendNotification);
            toggles[3]->setToggleState (e.reduceAnimations, dontSendNotification);
        }
        void layout (Rectangle<int> r) override
        {
            r.removeFromTop (8);
            const int rowH = jmin (84, r.getHeight() / 4);
            rows.clear();
            for (auto* t : toggles)
            {
                auto row = r.removeFromTop (rowH).reduced (0, 4);
                rows.add (row);
                t->setBounds (row.reduced (16, 0).removeFromTop (row.getHeight() / 2 + 4).withTrimmedTop (6));
            }
        }
        void paintContent (Graphics& g, Rectangle<int>) override
        {
            for (int i = 0; i < rows.size(); ++i)
            {
                Style::well (g, rows[i].toFloat(), 6.0f);
                drawBody (g, descs[i], rows[i].reduced (16, 0).withTrimmedTop (rows[i].getHeight() / 2 + 6).withTrimmedLeft (30), 2, 12.5f);
            }
        }
    private:
        void apply (int i)
        {
            auto& e = ctx.engine;
            const bool on = toggles[i]->getToggleState();
            if (i == 0)
            {
                if (Guide::dryRun) return;   // snapshots never touch the registry
                if (on) WindowsRegistry::setValue (kRunKey, "\"" + File::getSpecialLocation (File::currentExecutableFile).getFullPathName() + "\" --minimized");
                else WindowsRegistry::deleteValue (kRunKey);
                return;
            }
            if (i == 1) e.minimiseToTray = on;
            if (i == 2) e.showIntro = on;
            if (i == 3) { e.reduceAnimations = on; Animator::get().enabled = ! on; }
            if (e.uiState == nullptr) e.uiState = std::make_unique<XmlElement> ("UI");
            e.uiState->setAttribute ("minToTray", e.minimiseToTray);
            e.uiState->setAttribute ("intro", e.showIntro);
            e.uiState->setAttribute ("reduceAnim", e.reduceAnimations);
            Guide::saveSession (e);
        }
        OwnedArray<ToggleButton> toggles;
        StringArray descs;
        Array<Rectangle<int>> rows;
    };

    //==========================================================================
    class DonePage : public Page
    {
    public:
        explicit DonePage (Ctx& c) : Page (c, "DONE", "You're set up", "Here's how your sound flows now. Talk into your mic - Discord hears B1.")
        {
            guide.setTooltip ("The illustrated setup guide (opens in your browser)");
            guide.onClick = [] { if (auto f = guideFile(); f.existsAsFile()) f.startAsProcess(); };
            litKey (tour);
            tour.setTooltip ("A 12-step tour of the mixer and workspace (you can skip it any time)");
            tour.onClick = [this] { ctx.wiz.close (true); };
            finish.setTooltip ("Close setup and start using VoxDeck");
            finish.onClick = [this] { ctx.wiz.close (false); };
            for (auto* b : { &guide, &tour, &finish }) addAndMakeVisible (b);
        }
        static File guideFile()
        {
            auto dir = File::getSpecialLocation (File::currentExecutableFile).getParentDirectory();
            for (auto f : { dir.getChildFile ("VoxDeck-Setup-Guide.html"), dir.getChildFile ("installer").getChildFile ("VoxDeck-Setup-Guide.html") })
                if (f.existsAsFile()) return f;
            return {};
        }
        void enter() override
        {
            guide.setEnabled (guideFile().existsAsFile());
            if (! guide.isEnabled()) guide.setTooltip ("The setup guide isn't installed next to VoxDeck.exe");
            tour.setButtonText (Guide::tourDone() ? "TAKE THE TOUR AGAIN" : "TAKE THE TOUR");
        }
        void layout (Rectangle<int> r) override
        {
            auto side = r.removeFromRight (jmin (300, r.getWidth() / 3));
            side.removeFromTop (40);
            for (auto* b : { &tour, &guide, &finish }) { b->setBounds (side.removeFromTop (40)); side.removeFromTop (10); }
        }
        void paintContent (Graphics& g, Rectangle<int> r) override
        {
            auto side = r.removeFromRight (jmin (300, r.getWidth() / 3));
            r.removeFromRight (28);
            drawCaption (g, "YOUR ROUTING", r.removeFromTop (20));
            r.removeFromTop (6);
            paintDiagram (g, r);
            drawCaption (g, "WHAT'S NEXT", side.withHeight (20));
            auto& d = ctx.engine.devices;
            StringArray lines;
            lines.add ("Mic:  " + (ctx.engine.isAsio() ? d.asioDriver + " (ASIO)" : shortName (d.micIn, 40)));
            lines.add ("A1:  " + (ctx.engine.isAsio() ? d.asioDriver + " (ASIO)" : shortName (d.a1Out, 40)));
            lines.add ("B1:  " + shortName (d.b1Out, 40));
            lines.add ("B2:  " + shortName (d.b2Out, 40));
            drawBody (g, lines.joinIntoString ("\n"), side.withTrimmedTop (finish.getBottom() - side.getY() + 18), 5, 12.5f);
        }
    private:
        void paintDiagram (Graphics& g, Rectangle<int> area)
        {
            Style::well (g, area.toFloat(), 8.0f);
            auto r = area.reduced (18, 16).toFloat();
            auto& d = ctx.engine.devices;
            auto& det = ctx.det;
            const float colW = r.getWidth() / 4.0f, boxW = jmin (150.0f, colW - 22.0f), boxH = jmin (54.0f, r.getHeight() / 3.0f - 18.0f);
            auto box = [&] (int col, int row, const String& head, const String& sub, Colour c) -> Rectangle<float>
            {
                const float rowY = r.getY() + (r.getHeight() / 3.0f) * (row + 0.5f);
                auto b = Rectangle<float> (r.getX() + colW * col + (colW - boxW) * 0.5f, rowY - boxH * 0.5f, boxW, boxH);
                Style::surface (g, b, 5.0f, Theme::panel2, true);
                g.setColour (c);
                g.fillRect (b.withWidth (3.0f).reduced (0.0f, 6.0f));
                g.setFont (Style::font (12.5f, true));
                g.setColour (Theme::text);
                g.drawText (head, Rectangle<float> (b.getX() + 10.0f, b.getY() + 6.0f, b.getWidth() - 14.0f, 18.0f), Justification::centredLeft);
                g.setFont (Style::font (10.5f));
                g.setColour (Theme::dim.brighter (0.2f));
                g.drawFittedText (sub, Rectangle<float> (b.getX() + 10.0f, b.getY() + 26.0f, b.getWidth() - 14.0f, 16.0f).toNearestInt(), Justification::centredLeft, 1, 0.7f);
                return b;
            };
            auto wire = [&] (Rectangle<float> a, Rectangle<float> b, Colour c)
            {
                const Point<float> p0 (a.getRight(), a.getCentreY()), p1 (b.getX(), b.getCentreY());
                Path p;
                p.startNewSubPath (p0);
                const float mx = (p0.x + p1.x) * 0.5f;
                p.cubicTo (mx, p0.y, mx, p1.y, p1.x - 6.0f, p1.y);
                g.setColour (c.withAlpha (0.25f)); g.strokePath (p, PathStrokeType (5.0f));
                g.setColour (c); g.strokePath (p, PathStrokeType (1.8f));
                Path arrow; arrow.addTriangle (p1.x, p1.y, p1.x - 8.0f, p1.y - 4.5f, p1.x - 8.0f, p1.y + 4.5f);
                g.fillPath (arrow);
            };
            const auto mic = box (0, 0, "MIC", ctx.engine.isAsio() ? d.asioDriver : shortName (d.micIn, 24), Theme::accent);
            const auto apps = box (0, 2, "APPS + SOUNDS", "game, music, pads", Theme::accent);
            const auto fx = box (1, 0, "MIC FX", String (ctx.engine.micChain.size()) + " slot" + (ctx.engine.micChain.size() == 1 ? "" : "s"), Theme::accent);
            const auto b1 = box (2, 0, "B1  DISCORD MIC", shortName (d.b1Out, 24), Theme::accent2);
            const auto b2 = box (2, 1, "B2  GAME MIC", shortName (d.b2Out, 24), Theme::accent2);
            const auto a1 = box (2, 2, "A1  YOU HEAR", ctx.engine.isAsio() ? d.asioDriver : shortName (d.a1Out, 24), Theme::accent);
            const auto discord = box (3, 0, "DISCORD / OBS", det.cableIn.isNotEmpty() ? "mic: " + shortName (det.cableOut, 20)
                                                                                      : String ("needs VB-CABLE (step 4)"), det.cableIn.isNotEmpty() ? Theme::good : Theme::accent2);
            const auto games = box (3, 1, "GAMES / CHROME", "mic: " + shortName (det.steamMic.isNotEmpty() ? det.steamMic : String ("(no Steam mic)"), 20), Theme::good);
            const auto ears = box (3, 2, "HEADPHONES", "your ears", Theme::good);
            wire (mic, fx, Theme::accent);
            wire (fx, b1, Theme::accent2);
            wire (fx, b2, Theme::accent2);
            wire (fx, a1, Theme::accent.withAlpha (0.6f));
            wire (apps, a1, Theme::accent);
            wire (apps, b1, Theme::accent.withAlpha (0.45f));
            wire (b1, discord, Theme::good);
            wire (b2, games, Theme::good);
            wire (a1, ears, Theme::good);
        }
        TextButton guide { "OPEN SETUP GUIDE" }, tour { "TAKE THE TOUR" }, finish { "FINISH" };
    };
}

//==============================================================================
SetupWizard::SetupWizard (MainComponent& m) : mc (m)
{
    ctx = std::make_unique<Ctx> (mc, *this);
    ctx->det = Guide::detect (ctx->engine);
    setWantsKeyboardFocus (true);
    addAndMakeVisible (holder);
    pages.add (new WelcomePage (*ctx));
    pages.add (new MicPage (*ctx));
    pages.add (new HeadphonesPage (*ctx));
    pages.add (new CablePage (*ctx));
    pages.add (new ChannelsPage (*ctx));
    pages.add (new AppsPage (*ctx));
    pages.add (new LookPage (*ctx));
    pages.add (new DonePage (*ctx));
    for (auto* p : pages) holder.addChildComponent (p);

    litKey (next);
    next.setTooltip ("Save this page and go on (Enter)");
    back.setTooltip ("Previous page");
    skip.setTooltip ("Close setup - you can run it again from the menu (Run setup again)");
    next.onClick = [this]
    {
        pages[current]->commit();
        if (current == numPages() - 1) close (false);
        else goTo (current + 1);
    };
    back.onClick = [this] { if (current > 0) goTo (current - 1); };
    skip.onClick = [this] { close (false); };
    for (auto* b : { &back, &next, &skip }) addAndMakeVisible (b);

    mc.addComponentListener (this);
    mc.addAndMakeVisible (this);
    setBounds (mc.getLocalBounds());
    toFront (true);
    goTo (0, false);
    startTimerHz (30);
    if (Animator::get().enabled && ! Guide::dryRun) Animator::get().fadeIn (*this, 220);
}

SetupWizard::~SetupWizard()
{
    stopTimer();
    mc.removeComponentListener (this);
}

int SetupWizard::numPages() const { return pages.size(); }

void SetupWizard::componentMovedOrResized (Component&, bool, bool resizedNow)
{
    if (resizedNow) setBounds (mc.getLocalBounds());
}

Rectangle<int> SetupWizard::stripArea() const
{
    auto r = getLocalBounds().withTrimmedTop (62).withHeight (46);
    return r.withSizeKeepingCentre (jmin (1060, getWidth() - 64), r.getHeight());
}

Rectangle<int> SetupWizard::pageArea() const
{
    auto r = getLocalBounds().withTrimmedTop (62 + 46 + 10).withTrimmedBottom (70);
    return r.withSizeKeepingCentre (jmin (1060, getWidth() - 64), r.getHeight());
}

void SetupWizard::resized()
{
    holder.setBounds (pageArea().reduced (28, 22));
    layoutPages();
    auto foot = getLocalBounds().removeFromBottom (70).withSizeKeepingCentre (jmin (1060, getWidth() - 64), 70);
    auto row = foot.withSizeKeepingCentre (foot.getWidth(), 38);
    next.setBounds (row.removeFromRight (150));
    row.removeFromRight (10);
    back.setBounds (row.removeFromRight (110));
    skip.setBounds (row.removeFromLeft (130));
}

void SetupWizard::layoutPages()
{
    const auto area = holder.getLocalBounds();
    const float e = 1.0f - std::pow (1.0f - jlimit (0.0f, 1.0f, slide), 3.0f);
    const int w = area.getWidth();
    for (int i = 0; i < pages.size(); ++i)
    {
        auto* p = pages[i];
        if (i == current)
        {
            p->setBounds (area.translated (roundToInt (direction * w * (1.0f - e) * 0.35f), 0));
            p->setAlpha (0.25f + 0.75f * e);
            p->setVisible (true);
        }
        else if (i == previous && slide < 1.0f)
        {
            p->setBounds (area.translated (roundToInt (-direction * w * e * 0.35f), 0));
            p->setAlpha (1.0f - e);
            p->setVisible (true);
        }
        else p->setVisible (false);
    }
}

void SetupWizard::goTo (int page, bool animate)
{
    page = jlimit (0, numPages() - 1, page);
    direction = page >= current ? 1 : -1;
    previous = current;
    current = page;
    pages[current]->enter();
    animate = animate && Animator::get().enabled && ! Guide::dryRun && previous != current;
    slide = animate ? 0.0f : 1.0f;
    slideStart = Time::getMillisecondCounterHiRes();
    if (animate) startTimerHz (60);
    updateButtons();
    resized();
    repaint();
    if (! Guide::dryRun) grabKeyboardFocus();
}

void SetupWizard::finishAnimation()
{
    slide = 1.0f;
    layoutPages();
    for (int i = 0; i < 6; ++i) pages[current]->tick();
}

void SetupWizard::updateButtons()
{
    back.setEnabled (current > 0);
    next.setButtonText (current == numPages() - 1 ? "FINISH" : current == 0 ? "LET'S GO" : "NEXT");
    skip.setVisible (current < numPages() - 1);
}

void SetupWizard::redetect()
{
    ctx->det = Guide::detect (ctx->engine);
    pages[current]->enter();
    pages[current]->resized();
    repaint();
}

void SetupWizard::close (bool startTour)
{
    pages[current]->commit();
    if (! Guide::dryRun)
    {
        // skipped early: still leave a working setup (same defaults the pages suggest)
        auto& d = ctx->engine.devices;
        const auto& det = ctx->det;
        bool changed = false;
        auto fill = [&changed] (String& dst, const String& v) { if (dst.isEmpty() && v.isNotEmpty()) { dst = v; changed = true; } };
        fill (d.micIn, pick (det.ins, { "AudioBox", "Microphone (Realtek", "Microphone", "Mic" }));
        fill (d.a1Out, pick (det.outs, { "Speakers (3- AudioBox", "AudioBox", "Headphones", "Speakers (Realtek", "Speakers" }));
        fill (d.b1Out, det.cableIn);
        fill (d.b2Out, det.steamOut);
        if (changed) ctx->apply();
    }
    Guide::sWizardDone = true;
    if (ctx->engine.uiState == nullptr)
    {
        ctx->engine.uiState = std::make_unique<XmlElement> ("UI");
        ctx->engine.uiState->setAttribute ("intro", ctx->engine.showIntro);
        ctx->engine.uiState->setAttribute ("reduceAnim", ctx->engine.reduceAnimations);
        ctx->engine.uiState->setAttribute ("minToTray", ctx->engine.minimiseToTray);
    }
    Guide::saveSession (ctx->engine);
    Guide::refreshMixer (mc);
    Component::SafePointer<MainComponent> sp (&mc);
    setVisible (false);
    MessageManager::callAsync ([sp, startTour]
    {
        Guide::sWizard.reset();
        if (startTour && sp != nullptr) Guide::openTour (*sp);
    });
}

void SetupWizard::timerCallback()
{
    if (slide < 1.0f)
    {
        slide = (float) ((Time::getMillisecondCounterHiRes() - slideStart) / 320.0);
        if (slide >= 1.0f) { slide = 1.0f; startTimerHz (30); }
        layoutPages();
    }
    pages[current]->tick();
}

bool SetupWizard::keyPressed (const KeyPress& k)
{
    if (dynamic_cast<TextEditor*> (getCurrentlyFocusedComponent()) != nullptr) return false;
    if (k == KeyPress::returnKey || k == KeyPress::rightKey) { next.triggerClick(); return true; }
    if (k == KeyPress::leftKey) { if (current > 0) back.triggerClick(); return true; }
    return true;   // keep the mixer's shortcuts (Space = play...) out of the wizard
}

void SetupWizard::mouseDown (const MouseEvent& e)
{
    // the progress strip: click a step to jump there
    auto s = stripArea();
    if (! s.contains (e.getPosition())) return;
    const int i = jlimit (0, numPages() - 1, (e.x - s.getX()) * numPages() / jmax (1, s.getWidth()));
    if (i != current) { pages[current]->commit(); goTo (i); }
}

void SetupWizard::paint (Graphics& g)
{
    auto b = getLocalBounds().toFloat();
    g.setGradientFill (ColourGradient (Theme::bg2, 0.0f, 0.0f, Theme::bg, 0.0f, b.getBottom(), false));
    g.fillAll();
    g.setGradientFill (ColourGradient (Theme::accent.withAlpha (0.07f), b.getWidth() * 0.2f, 0.0f, Theme::accent.withAlpha (0.0f), b.getWidth() * 0.7f, b.getHeight() * 0.6f, true));
    g.fillRect (b);

    // header: brushed bar with the emblem, wordmark and "SETUP"
    auto head = b.removeFromTop (54.0f);
    Style::brushed (g, head);
    g.setColour (Colours::black.withAlpha (0.6f));
    g.drawHorizontalLine ((int) head.getBottom() - 1, 0.0f, head.getRight());
    {
        auto h = head.toNearestInt().withSizeKeepingCentre (jmin (1060, getWidth() - 64), 54);
        Style::logoEmblem (g, h.removeFromLeft (40).withSizeKeepingCentre (36, 36).toFloat(), 0.4f);
        h.removeFromLeft (10);
        const float ww = Style::wordmarkWidth (22.0f);
        Style::logoWordmark (g, Rectangle<float> ((float) h.getX(), (float) h.getCentreY() - 11.0f, ww, 22.0f));
        h.removeFromLeft ((int) ww + 14);
        Style::engraved (g, "SETUP", h.removeFromLeft (80), Justification::centredLeft, 13.0f, Theme::accent);
        Style::engraved (g, "STEP " + String (current + 1) + " OF " + String (numPages()), h, Justification::centredRight, 11.0f);
    }

    // progress strip: an LED per step on a lit track
    {
        auto s = stripArea().toFloat();
        const int n = numPages();
        const float segW = s.getWidth() / n;
        auto track = Rectangle<float> (s.getX() + segW * 0.5f, s.getY() + 9.0f, segW * (n - 1), 4.0f);
        Style::well (g, track.expanded (1.0f, 1.0f), 2.0f);
        const float shown = (float) previous + ((float) current - (float) previous) * jlimit (0.0f, 1.0f, slide);
        Style::litFill (g, track.withWidth (segW * jmax (0.0f, previous < 0 ? (float) current : shown)), 2.0f, Theme::accent);
        for (int i = 0; i < n; ++i)
        {
            const float cx = s.getX() + segW * (i + 0.5f);
            const bool cur = i == current, done = i < current;
            Style::led (g, Rectangle<float> (cx - 7.0f, s.getY() + 4.0f, 14.0f, 14.0f), Theme::accent, cur ? 1.0f : done ? 0.55f : 0.0f);
            g.setFont (Style::font (10.5f, cur));
            g.setColour (cur ? Theme::text : done ? Theme::accent.withAlpha (0.75f) : Theme::dim);
            g.drawFittedText (pages[i]->stepName, Rectangle<float> (cx - segW * 0.5f, s.getY() + 22.0f, segW, 16.0f).toNearestInt(), Justification::centred, 1, 0.7f);
        }
    }

    // the page panel: anodised plate with screws
    auto panel = pageArea().toFloat();
    Style::surface (g, panel, 10.0f, Theme::panel, true);
    Style::screws (g, panel, 9.0f);
}

//==============================================================================
// --snapshot-guide <dir> [--size WxH]: renders each wizard page and three tour steps offscreen with a throwaway session.
namespace
{
    struct SnapshotRun
    {
        File dir;
        std::vector<Point<int>> sizes;
        std::function<void()> done;
        std::unique_ptr<MainComponent> mc;
        size_t sizeIndex = 0;
        StringArray log;

        File session() const { return dir.getChildFile ("guide-session.xml"); }

        void writeSession()
        {
            // no devices at all, and the APP strips off: nothing gets opened or captured
            XmlElement x ("VoxDeck");
            x.setAttribute ("layout", 2);
            auto* d = x.createNewChildElement ("Devices");
            d->setAttribute ("type", "Windows Audio (Low Latency Mode)");
            for (auto* a : { "mic", "b1", "a1", "a2", "b2", "aux" }) d->setAttribute (a, String());
            const char* labels[] = { "DESKTOP", "DISCORD", "SPOTIFY" };
            for (int a = 0; a < NumApps; ++a)
            {
                auto* e = d->createNewChildElement ("App");
                e->setAttribute ("index", a); e->setAttribute ("label", labels[a]); e->setAttribute ("device", String()); e->setAttribute ("on", false);
            }
            auto* ui = x.createNewChildElement ("UI");
            ui->setAttribute ("mixer", true);
            ui->setAttribute ("panes", "100");
            ui->setAttribute ("intro", true);
            session().replaceWithText (x.toString());
        }

        void save (const String& name)
        {
            Animator::get().finishAll();
            auto img = mc->createComponentSnapshot (mc->getLocalBounds());
            const auto f = dir.getChildFile (name + "-" + String (mc->getWidth()) + "x" + String (mc->getHeight()) + ".png");
            f.deleteFile();
            FileOutputStream os (f);
            if (os.openedOk()) { PNGImageFormat().writeImageToStream (img, os); log.add ("wrote " + f.getFileName()); }
            else log.add ("FAILED " + f.getFullPathName());
        }

        void next()
        {
            if (sizeIndex >= sizes.size())
            {
                dir.getChildFile ("guide-snapshots.txt").replaceWithText (log.joinIntoString ("\n"));
                Engine::sessionOverride = File();
                if (done) done();
                return;
            }
            const auto sz = sizes[sizeIndex++];
            writeSession();
            mc = std::make_unique<MainComponent>();
            mc->setSize (sz.x, sz.y);
            // a few drum sounds in the rack so the pads step has something to click
            const File drums ("C:/Program Files/Image-Line/FL Studio 21/Data/Patches/Packs/Legacy/Drums/Dance");
            StringArray files;
            for (auto* n : { "Basic 808 Kick.wav", "Basic 808 Snare.wav", "Basic 808 Clap.wav", "Basic 808 Hat.wav" })
                if (drums.getChildFile (n).existsAsFile()) files.add (drums.getChildFile (n).getFullPathName());
            if (! files.isEmpty()) mc->getBoard().addFiles (files);
            Timer::callAfterDelay (2500, [this] { capture(); });
        }

        void capture()
        {
            auto& m = *mc;
            m.settleLayout();
            Guide::openWizard (m);
            auto* w = Guide::sWizard.get();
            const char* names[] = { "welcome", "mic", "headphones", "virtual-mic", "channels", "apps", "look", "done" };
            for (int i = 0; i < w->numPages(); ++i)
            {
                w->goTo (i, false);
                w->finishAnimation();
                save (String ("wizard-") + String (i + 1) + "-" + names[i]);
            }
            Guide::pretendNoCable = true;
            w->goTo (3, false);
            w->redetect();
            w->finishAnimation();
            save ("wizard-4b-virtual-mic-missing");
            Guide::pretendNoCable = false;
            Guide::sWizard.reset();

            Guide::openTour (m);
            auto* t = Guide::sTour.get();
            for (int s : { 0, 6, 9 })
            {
                t->goTo (s, false);
                m.settleLayout();
                Animator::get().finishAll();
                t->finishAnimation();
                save ("tour-step-" + String (s + 1));
            }
            Guide::sTour.reset();
            mc.reset();
            MessageManager::callAsync ([this] { next(); });
        }
    };
    std::unique_ptr<SnapshotRun> snapshotRun;
}

void Guide::runSnapshots (const StringArray& args, std::function<void()> done)
{
    snapshotRun = std::make_unique<SnapshotRun>();
    auto& r = *snapshotRun;
    r.dir = File (args[args.indexOf ("--snapshot-guide") + 1]);
    r.dir.createDirectory();
    if (args.contains ("--size"))
    {
        const auto sz = args[args.indexOf ("--size") + 1];
        r.sizes.push_back ({ sz.upToFirstOccurrenceOf ("x", false, true).getIntValue(), sz.fromFirstOccurrenceOf ("x", false, true).getIntValue() });
    }
    else r.sizes = { { 1440, 920 }, { 1180, 720 } };
    r.done = [done] { MessageManager::callAsync ([done] { snapshotRun.reset(); if (done) done(); }); };
    Engine::sessionOverride = r.session();
    Engine::safeOutputs = true;
    MainComponent::headless = true;
    dryRun = true;
    r.next();
}
