#ifndef NOMINMAX
 #define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
 #define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <audiopolicy.h>
#include <endpointvolume.h>
#include <functiondiscoverykeys_devpkey.h>
#include <map>
#include <set>

#include "AppMixer.h"
#include "MainComponent.h"   // MeterComp, VoxLookAndFeel
#include "Style.h"

namespace
{
    template <typename T> void rel (T*& p) { if (p != nullptr) { p->Release(); p = nullptr; } }

    struct Sess
    {
        DWORD pid = 0;
        juce::String device, exe, path;
        IAudioSessionControl* ctl = nullptr;
        ISimpleAudioVolume* vol = nullptr;
        IAudioMeterInformation* meter = nullptr;
        AudioSessionState state = AudioSessionStateInactive;
        void release() { rel (meter); rel (vol); rel (ctl); }
    };
}

namespace AppCap
{
//==============================================================================
Mixer::Mixer() { wake = CreateEventW (nullptr, FALSE, FALSE, nullptr); }

Mixer::~Mixer()
{
    *alive = false;
    quit = true;
    if (wake != nullptr) SetEvent ((HANDLE) wake);
    if (thread.joinable()) thread.join();
    if (wake != nullptr) CloseHandle ((HANDLE) wake);
}

void Mixer::updateRun()
{
    bool want = fast.load();
    { std::lock_guard<std::mutex> g (lock); want = want || ! locks.empty(); }
    if (want && ! thread.joinable())
    {
        quit = false;
        rev = 0;
        thread = std::thread ([this] { run(); });
    }
    else if (! want && thread.joinable())
    {
        quit = true;
        SetEvent ((HANDLE) wake);
        thread.join();
        std::lock_guard<std::mutex> g (lock);
        snapshot.clear();
    }
    else if (want) SetEvent ((HANDLE) wake);
}

void Mixer::setFast (bool open) { fast = open; updateRun(); }
void Mixer::refreshNow() { needEnum = true; SetEvent ((HANDLE) wake); }

void Mixer::post (Cmd c)
{
    { std::lock_guard<std::mutex> g (lock); cmds.push_back (std::move (c)); }
    SetEvent ((HANDLE) wake);
}

void Mixer::setVolume (const Target& t, float v)
{
    v = juce::jlimit (0.0f, 1.0f, v);
    { std::lock_guard<std::mutex> g (lock); for (auto& l : locks) if (l.target == t) l.volume = v; }
    post ({ t, 0, v });
}

void Mixer::setMute (const Target& t, bool m)
{
    { std::lock_guard<std::mutex> g (lock); for (auto& l : locks) if (l.target == t) l.mute = m; }
    post ({ t, 1, m ? 1.0f : 0.0f });
}

void Mixer::setLock (const Target& t, bool on, float volume, bool mute)
{
    {
        std::lock_guard<std::mutex> g (lock);
        locks.erase (std::remove_if (locks.begin(), locks.end(), [&] (const VolumeLock& l) { return l.target == t; }), locks.end());
        if (on) locks.push_back ({ t, juce::jlimit (0.0f, 1.0f, volume), mute });
    }
    updateRun();
}

void Mixer::setLocks (std::vector<VolumeLock> l)
{
    { std::lock_guard<std::mutex> g (lock); locks = std::move (l); }
    updateRun();
}

std::vector<VolumeLock> Mixer::getLocks() const
{
    std::lock_guard<std::mutex> g (lock);
    return locks;
}

std::vector<MixerRow> Mixer::rows() const
{
    std::lock_guard<std::mutex> g (lock);
    return snapshot;
}

//==============================================================================
void Mixer::run()
{
    const HRESULT chr = CoInitializeEx (nullptr, COINIT_MULTITHREADED);
    IMMDeviceEnumerator* en = nullptr;
    CoCreateInstance (__uuidof (MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof (IMMDeviceEnumerator), (void**) &en);

    std::vector<Sess> sess;
    std::set<DWORD> known;
    juce::uint32 lastEnum = 0;
    bool first = true;
    const DWORD self = GetCurrentProcessId();

    auto forTarget = [&] (const Target& t, auto fn)
    {
        for (auto& s : sess) if (t.matches (s.exe, s.path)) fn (s);
    };

    while (! quit.load())
    {
        WaitForSingleObject ((HANDLE) wake, fast.load() ? 100 : 1000);
        if (quit.load()) break;
        const auto now = juce::Time::getMillisecondCounter();

        // ---- (re)enumerate the sessions of every active playback device about once a second
        if (en != nullptr && (first || needEnum.exchange (false) || now - lastEnum >= 1000))
        {
            for (auto& s : sess) s.release();
            sess.clear();
            first = false;
            lastEnum = now;
            std::map<DWORD, std::pair<juce::String, juce::String>> byPid;
            IMMDeviceCollection* coll = nullptr;
            if (SUCCEEDED (en->EnumAudioEndpoints (eRender, DEVICE_STATE_ACTIVE, &coll)))
            {
                UINT count = 0; coll->GetCount (&count);
                for (UINT i = 0; i < count; ++i)
                {
                    IMMDevice* dev = nullptr;
                    if (FAILED (coll->Item (i, &dev))) continue;
                    juce::String devName;
                    IPropertyStore* props = nullptr;
                    if (SUCCEEDED (dev->OpenPropertyStore (STGM_READ, &props)))
                    {
                        PROPVARIANT pv; PropVariantInit (&pv);
                        if (SUCCEEDED (props->GetValue (PKEY_Device_FriendlyName, &pv)) && pv.vt == VT_LPWSTR) devName = juce::String (pv.pwszVal);
                        PropVariantClear (&pv);
                        props->Release();
                    }
                    IAudioSessionManager2* mgr = nullptr;
                    IAudioSessionEnumerator* se = nullptr;
                    if (SUCCEEDED (dev->Activate (__uuidof (IAudioSessionManager2), CLSCTX_ALL, nullptr, (void**) &mgr))
                        && SUCCEEDED (mgr->GetSessionEnumerator (&se)))
                    {
                        int n = 0; se->GetCount (&n);
                        for (int k = 0; k < n; ++k)
                        {
                            Sess s;
                            IAudioSessionControl2* c2 = nullptr;
                            if (FAILED (se->GetSession (k, &s.ctl))) continue;
                            DWORD pid = 0;
                            bool keep = false;
                            if (SUCCEEDED (s.ctl->QueryInterface (__uuidof (IAudioSessionControl2), (void**) &c2)))
                            {
                                s.ctl->GetState (&s.state);
                                keep = c2->IsSystemSoundsSession() != S_OK && SUCCEEDED (c2->GetProcessId (&pid)) && pid != 0 && pid != self
                                       && s.state != AudioSessionStateExpired;
                                c2->Release();
                            }
                            if (keep)
                            {
                                s.pid = pid; s.device = devName;
                                keep = SUCCEEDED (s.ctl->QueryInterface (__uuidof (ISimpleAudioVolume), (void**) &s.vol));
                                s.ctl->QueryInterface (__uuidof (IAudioMeterInformation), (void**) &s.meter);
                            }
                            if (! keep) { s.release(); continue; }
                            auto it = byPid.find (pid);
                            if (it == byPid.end())
                            {
                                const auto path = processImagePath (pid);
                                it = byPid.emplace (pid, std::make_pair (path.isNotEmpty() ? juce::File (path).getFileName() : juce::String(), path)).first;
                            }
                            s.exe = it->second.first; s.path = it->second.second;
                            if (s.exe.isEmpty()) { s.release(); continue; }   // gone already
                            sess.push_back (s);
                        }
                    }
                    rel (se); rel (mgr); rel (dev);
                }
                coll->Release();
            }

            // a program that has just appeared gets its pinned volume (and again whenever it restarts)
            std::set<DWORD> now_;
            for (auto& s : sess) now_.insert (s.pid);
            std::vector<VolumeLock> lk;
            { std::lock_guard<std::mutex> g (lock); lk = locks; }
            for (auto& l : lk)
                for (auto& s : sess)
                    if (known.count (s.pid) == 0 && l.target.matches (s.exe, s.path))
                    {
                        s.vol->SetMasterVolume (l.volume, nullptr);
                        s.vol->SetMute (l.mute ? TRUE : FALSE, nullptr);
                    }
            known = std::move (now_);
        }

        // ---- commands from the UI (only ever touch the sessions of the program they name)
        std::vector<Cmd> todo;
        { std::lock_guard<std::mutex> g (lock); todo.swap (cmds); }
        for (auto& c : todo)
            forTarget (c.target, [&] (Sess& s)
            {
                if (c.kind == 0) s.vol->SetMasterVolume (c.value, nullptr);
                else s.vol->SetMute (c.value > 0.5f ? TRUE : FALSE, nullptr);
            });

        // ---- read volume / mute / peak and publish
        std::vector<MixerRow> out;
        for (auto& s : sess)
        {
            const Target t { s.exe, s.path };
            auto it = std::find_if (out.begin(), out.end(), [&] (const MixerRow& r) { return r.target == t; });
            if (it == out.end())
            {
                out.emplace_back();
                it = out.end() - 1;
                it->target = t; it->exe = s.exe; it->path = s.path; it->volume = 0.0f; it->muted = true;
            }
            float v = 1.0f; BOOL m = FALSE; float pk = 0.0f;
            s.vol->GetMasterVolume (&v); s.vol->GetMute (&m);
            if (s.meter != nullptr) s.meter->GetPeakValue (&pk);
            AudioSessionState st = AudioSessionStateInactive;
            s.ctl->GetState (&st);
            it->volume = juce::jmax (it->volume, v);
            it->muted = it->muted && m != FALSE;
            it->peak = juce::jmax (it->peak, pk);
            it->active = it->active || st == AudioSessionStateActive;
            it->devices.addIfNotAlreadyThere (s.device);
            if (st == AudioSessionStateActive) it->activeDevices.addIfNotAlreadyThere (s.device);
            if (std::find (it->pids.begin(), it->pids.end(), (unsigned long) s.pid) == it->pids.end()) it->pids.push_back (s.pid);
        }
        {
            std::lock_guard<std::mutex> g (lock);
            for (auto& r : out)
                for (auto& l : locks) if (l.target.matches (r.exe, r.path)) r.locked = true;
            for (auto& l : locks)   // pinned apps that aren't running stay listed so they can be unpinned
                if (std::none_of (out.begin(), out.end(), [&] (const MixerRow& r) { return r.locked && l.target.matches (r.exe, r.path); }))
                {
                    MixerRow r; r.target = l.target; r.exe = l.target.exe; r.path = l.target.path;
                    r.volume = l.volume; r.muted = l.mute; r.running = false; r.locked = true;
                    out.push_back (r);
                }
            std::stable_sort (out.begin(), out.end(), [] (const MixerRow& a, const MixerRow& b)
            {
                if (a.running != b.running) return a.running;
                if (a.active != b.active) return a.active;
                return a.exe.compareIgnoreCase (b.exe) < 0;
            });
            snapshot = std::move (out);
        }
        ++rev;
    }
    for (auto& s : sess) s.release();
    rel (en);
    if (chr == S_OK || chr == S_FALSE) CoUninitialize();
}

//==============================================================================
// panel
using namespace juce;

struct MixerPanel::RowComp : public Component
{
    static constexpr int rowH = 56;
    Mixer& mixer;
    std::function<void()> dirty;
    Target target;
    String title, devicesText;
    bool dup = false, active = false, running = true;
    float vol = 1.0f;
    Image icon;
    Slider fader { Slider::LinearHorizontal, Slider::NoTextBox };
    TextButton mute { "MUTE" }, lock { "PIN" };
    MeterComp meter;

    RowComp (Mixer& m, std::function<void()> d, const MixerRow& r) : mixer (m), dirty (std::move (d)), target (r.target)
    {
        icon = iconFor (r.path, 32);
        fader.setRange (0.0, 1.0, 0.01);
        fader.getProperties().set ("fader", true);
        fader.setDoubleClickReturnValue (true, 1.0);
        fader.setTooltip ("This app's Windows volume (the same slider as in the Windows Volume Mixer). Double-click: 100%");
        fader.onValueChange = [this]
        {
            mixer.setVolume (target, (float) fader.getValue());
            vol = (float) fader.getValue();
            if (lock.getToggleState() && dirty) dirty();
            repaint();
        };
        mute.setClickingTogglesState (true);
        mute.setColour (TextButton::buttonOnColourId, Theme::danger);
        mute.setTooltip ("Mute this app in Windows");
        mute.onClick = [this] { mixer.setMute (target, mute.getToggleState()); if (lock.getToggleState() && dirty) dirty(); };
        lock.setClickingTogglesState (true);
        lock.setColour (TextButton::buttonOnColourId, Theme::accent2);
        lock.setTooltip ("Pin this volume: VoxDeck sets it again whenever this app starts. Windows owns the volume otherwise; VoxDeck remembers nothing unless pinned.");
        lock.onClick = [this]
        {
            mixer.setLock (target, lock.getToggleState(), (float) fader.getValue(), mute.getToggleState());
            if (dirty) dirty();
        };
        meter.horizontal = true;
        for (Component* c : { (Component*) &fader, (Component*) &mute, (Component*) &lock, (Component*) &meter }) addAndMakeVisible (c);
        update (r);
    }

    void update (const MixerRow& r)
    {
        active = r.active; running = r.running;
        devicesText = r.running ? r.devices.joinIntoString (", ") : String ("not running");
        vol = r.volume;
        if (! fader.isMouseButtonDown() && std::abs (fader.getValue() - r.volume) > 0.004) fader.setValue (r.volume, dontSendNotification);
        mute.setToggleState (r.muted, dontSendNotification);
        lock.setToggleState (r.locked, dontSendNotification);
        meter.setLevels (r.peak, r.peak);
        fader.setEnabled (r.running); mute.setEnabled (r.running);
        setAlpha (r.running && r.active ? 1.0f : (r.running ? 0.7f : 0.5f));
        repaint (getLocalBounds().removeFromTop (rowH - 22));
    }

    void paint (Graphics& g) override
    {
        auto b = getLocalBounds();
        g.setColour (Colours::black.withAlpha (0.35f));
        g.drawHorizontalLine (b.getBottom() - 1, 6.0f, (float) getWidth() - 6.0f);
        auto ib = juce::Rectangle<int> (10, (rowH - 28) / 2, 28, 28);
        if (icon.isValid()) g.drawImage (icon, ib.toFloat(), RectanglePlacement::centred);
        else { g.setColour (Theme::panel2); g.fillRoundedRectangle (ib.toFloat(), 5.0f); }
        auto tb = juce::Rectangle<int> (46, 0, 250, rowH);
        g.setColour (Theme::text);
        g.setFont (Style::font (14.0f, true));
        g.drawText (dup ? target.describe() : target.exe, tb.withHeight (24).withY (5), Justification::bottomLeft, true);
        g.setColour (Theme::dim);
        g.setFont (Style::font (11.0f));
        g.drawFittedText (target.path.isNotEmpty() ? target.path : String(), tb.withHeight (14).withY (29), Justification::topLeft, 1, 0.7f);
        g.setColour (Theme::accent.withAlpha (0.85f));
        g.drawFittedText ("> " + devicesText, tb.withHeight (14).withY (41), Justification::topLeft, 1, 0.7f);
        g.setColour (Theme::text.withAlpha (0.9f));
        g.setFont (Style::font (12.0f, true));
        g.drawText (String (roundToInt (vol * 100.0f)) + "%", juce::Rectangle<int> (getWidth() - 160, 4, 46, 18), Justification::centredRight);
    }

    void resized() override
    {
        auto r = getLocalBounds().withTrimmedLeft (304).reduced (4, 6);
        auto btns = r.removeFromRight (104);
        mute.setBounds (btns.removeFromLeft (50)); btns.removeFromLeft (4);
        lock.setBounds (btns);
        r.removeFromRight (8);
        fader.setBounds (r.removeFromTop (22).withTrimmedRight (50));
        meter.setBounds (r.withTrimmedTop (4).withHeight (10).withTrimmedRight (50));
    }
};

class MixerPanel::List : public Component
{
public:
    OwnedArray<RowComp> rows;
    void layout()
    {
        for (int i = 0; i < rows.size(); ++i) rows[i]->setBounds (0, i * RowComp::rowH, getWidth(), RowComp::rowH);
        setSize (getWidth(), jmax (1, rows.size()) * RowComp::rowH);
    }
    String message;
    void paint (Graphics& g) override
    {
        if (rows.isEmpty())
        {
            g.setColour (Theme::dim);
            g.setFont (Style::font (13.0f));
            g.drawText (message, getLocalBounds().reduced (14, 0).withHeight (60), Justification::centredLeft);
        }
    }
};

MixerPanel::MixerPanel (Mixer& m, std::function<void()> d) : mixer (m), mixerAlive (m.alive), dirty (std::move (d))
{
    list = std::make_unique<List>();
    list->message = "Reading the Windows audio sessions...";
    view.setViewedComponent (list.get(), false);
    view.setScrollBarsShown (true, false);
    addAndMakeVisible (view);
    setSize (width, height);
    mixer.setFast (true);   // 10 Hz while we're open
    startTimer (100);
}

MixerPanel::~MixerPanel()
{
    stopTimer();
    if (*mixerAlive) mixer.setFast (false);
}

int MixerPanel::numRows() const { return list->rows.size(); }

void MixerPanel::resized()
{
    auto r = getLocalBounds().reduced (6, 8);
    r.removeFromTop (46);
    view.setBounds (r);
    list->setSize (view.getMaximumVisibleWidth(), list->getHeight());
    list->layout();
}

void MixerPanel::paint (Graphics& g)
{
    g.fillAll (Theme::panel);
    auto r = getLocalBounds().reduced (12, 8);
    g.setColour (Theme::text);
    g.setFont (Style::display (16.0f));
    g.drawText ("APP VOLUMES", r.removeFromTop (22), Justification::centredLeft);
    g.setColour (Theme::dim);
    g.setFont (Style::font (11.5f));
    g.drawFittedText ("The same volume and mute as Windows' Volume Mixer: change it here or there. PIN keeps a volume for an app and sets it again when the app starts.",
                      r.removeFromTop (28), Justification::topLeft, 2, 0.9f);
    Style::well (g, view.getBounds().toFloat().expanded (2.0f), 6.0f);
}

void MixerPanel::timerCallback()
{
    if (! *mixerAlive) { stopTimer(); return; }
    if (mixer.revision() == 0) return;
    loaded = true;
    const auto rows = mixer.rows();
    String k;
    for (auto& r : rows) k << r.target.exe.toLowerCase() << "|" << Target::normalisePath (r.path) << ";";
    if (k != keys)
    {
        keys = k;
        list->rows.clear();
        for (auto& r : rows)
        {
            auto* c = list->rows.add (new RowComp (mixer, dirty, r));
            list->addAndMakeVisible (c);
        }
        for (auto* c : list->rows)   // Discord / Picklecord: show which one
            c->dup = std::count_if (rows.begin(), rows.end(), [&] (const MixerRow& o) { return o.exe.equalsIgnoreCase (c->target.exe); }) > 1;
        list->message = "No app has an audio session right now. Start something that plays sound.";
        resized();
        repaint();
    }
    else
        for (int i = 0; i < rows.size() && i < list->rows.size(); ++i) list->rows[i]->update (rows[(size_t) i]);
}

void openMixerPanel (Mixer& m, std::function<void()> dirty, Component& anchor)
{
    auto p = std::make_unique<MixerPanel> (m, std::move (dirty));
    auto* top = anchor.getTopLevelComponent();
    CallOutBox::launchAsynchronously (std::move (p), top->getLocalArea (&anchor, anchor.getLocalBounds()), top);
}

Image renderMixerPanel (Mixer& m, LookAndFeel* lf)
{
    MixerPanel p (m, {});
    if (lf != nullptr) p.setLookAndFeel (lf);
    for (int i = 0; i < 80 && m.revision() == 0; ++i) Thread::sleep (50);   // the first read
    p.refreshNow();
    Thread::sleep (150);
    p.refreshNow();
    auto img = p.createComponentSnapshot (p.getLocalBounds(), true, 1.0f);
    p.setLookAndFeel (nullptr);
    return img;
}
}
