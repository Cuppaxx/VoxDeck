#include "AppPicker.h"
#include "Style.h"

namespace AppPicker
{
using namespace juce;

void showSourceMenu (Engine& engine, int app, Component& anchor, std::function<void()> changed, std::function<void()> rename)
{
    auto& a = engine.devices.apps[app];
    const bool ok = AppCap::isSupported();
    const auto names = engine.outputNames();
    PopupMenu m, dev;
    dev.addItem (2, "Windows default output", true, a.on && a.sourceType == AppCap::SourceDevice && a.device.isEmpty());
    for (int i = 0; i < names.size(); ++i)
        dev.addItem (100 + i, names[i], true, a.on && a.sourceType == AppCap::SourceDevice && names[i] == a.device);

    m.addSectionHeader ("What this strip captures");
    m.addItem (1, "Off", true, ! a.on);
    m.addSubMenu ("Device loopback - everything played on...", dev, true, nullptr, a.on && a.sourceType == AppCap::SourceDevice);
    String appsLabel = "Apps...";
    if (a.sourceType == AppCap::SourceApps && ! a.targets.empty())
    {
        StringArray t; for (auto& x : a.targets) t.add (x.describe());
        appsLabel << "   (" << t.joinIntoString (", ") << ")";
    }
    if (! ok) appsLabel << "   (needs Windows 10 2004 or newer)";
    m.addItem (3, appsLabel, ok, a.on && a.sourceType == AppCap::SourceApps);
    m.addItem (4, String ("Everything else") + (ok ? "   (all other apps, minus the other strips)" : "   (needs Windows 10 2004 or newer)"),
               ok, a.on && a.sourceType == AppCap::SourceEverything);
    m.addSeparator();
    m.addItem (5, "Rename...");

    Component::SafePointer<Component> safe (&anchor);
    m.showMenuAsync (PopupMenu::Options().withTargetComponent (&anchor), [&engine, app, names, safe, changed, rename] (int r)
    {
        if (r == 0) return;
        auto& a = engine.devices.apps[app];
        if (r == 5) { if (rename) rename(); return; }
        if (r == 1) a.on = false;
        else if (r == 2 || r >= 100) { engine.setAppSourceType (app, AppCap::SourceDevice); a.device = r == 2 ? String() : names[r - 100]; }
        else if (r == 4) engine.setAppSourceType (app, AppCap::SourceEverything);
        else if (r == 3)
        {
            if (a.sourceType != AppCap::SourceApps || ! a.on)
            {
                engine.setAppSourceType (app, AppCap::SourceApps);
                engine.applyDevices();
                if (changed) changed();
            }
            if (safe != nullptr) openPicker (engine, app, *safe, changed);
            return;
        }
        engine.applyDevices();
        if (changed) changed();
    });
}

//==============================================================================
struct Picker::Row
{
    AppCap::Target target;
    String exe, path, devices, note;
    Image icon;
    bool running = false, playing = false, checked = false;
};

class Picker::List : public Component
{
public:
    std::vector<Row> rows;
    OwnedArray<ToggleButton> boxes;
    std::function<void (const AppCap::Target&, bool)> onToggle;

    void setRows (std::vector<Row> r)
    {
        rows = std::move (r);
        boxes.clear();
        for (size_t i = 0; i < rows.size(); ++i)
        {
            auto* b = boxes.add (new ToggleButton());
            b->setToggleState (rows[i].checked, dontSendNotification);
            b->setTooltip (rows[i].path);
            b->onClick = [this, i, b] { rows[i].checked = b->getToggleState(); if (onToggle) onToggle (rows[i].target, rows[i].checked); repaint(); };
            addAndMakeVisible (b);
        }
        setSize (getWidth(), jmax (1, (int) rows.size()) * rowH);
        resized();
        repaint();
    }
    void resized() override
    {
        for (int i = 0; i < boxes.size(); ++i) boxes[i]->setBounds (8, i * rowH + (rowH - 24) / 2, 24, 24);
    }
    void paint (Graphics& g) override
    {
        if (rows.empty())
        {
            g.setColour (Theme::dim);
            g.setFont (Style::font (13.0f));
            g.drawText ("No app is playing sound right now. Start it, then press REFRESH.", getLocalBounds().reduced (12, 0), Justification::centredLeft);
            return;
        }
        for (size_t i = 0; i < rows.size(); ++i)
        {
            auto& r = rows[i];
            auto b = Rectangle<int> (0, (int) i * rowH, getWidth(), rowH);
            if (r.checked) { g.setColour (Theme::accent.withAlpha (0.08f)); g.fillRect (b); }
            g.setColour (Colours::black.withAlpha (0.35f));
            g.drawHorizontalLine (b.getBottom() - 1, 6.0f, (float) getWidth() - 6.0f);
            const float alpha = r.running ? 1.0f : 0.5f;
            auto ib = Rectangle<int> (40, b.getY() + (rowH - 28) / 2, 28, 28);
            if (r.icon.isValid()) g.drawImage (r.icon, ib.toFloat(), RectanglePlacement::centred);
            else { g.setColour (Theme::panel2); g.fillRoundedRectangle (ib.toFloat(), 5.0f); }
            auto tb = b.withTrimmedLeft (78).withTrimmedRight (10);
            auto right = tb.removeFromRight (120);
            g.setColour (Theme::text.withAlpha (alpha));
            g.setFont (Style::font (14.0f, true));
            // the folder only when two listed programs share an exe name (Discord / Picklecord); the path is shown anyway
            const bool dup = std::count_if (rows.begin(), rows.end(), [&] (const Row& o) { return o.exe.equalsIgnoreCase (r.exe); }) > 1;
            const auto title = dup ? r.target.describe() : r.exe;
            g.drawText (title, tb.withHeight (22).withY (b.getY() + 4), Justification::bottomLeft, true);
            g.setColour (Theme::dim.withAlpha (alpha));
            g.setFont (Style::font (11.5f));
            g.drawFittedText (r.path.isNotEmpty() ? r.path : String ("(any ") + r.exe + ")", tb.withHeight (16).withY (b.getY() + 25), Justification::topLeft, 1, 0.7f);
            // state on the right: playing LED, or why it's dim
            auto led = right.removeFromLeft (14).withSizeKeepingCentre (8, 8).toFloat();
            Style::led (g, led, r.playing ? Theme::good : Theme::dim, r.playing ? 1.0f : 0.15f);
            g.setColour (r.note.isNotEmpty() ? Theme::accent2 : Theme::dim);
            g.setFont (Style::font (11.0f));
            g.drawFittedText (r.note.isNotEmpty() ? r.note : (! r.running ? String ("not running") : r.playing ? String ("playing") : String ("quiet")),
                              right.reduced (4, 0), Justification::centredLeft, 2, 0.8f);
        }
    }
};

Picker::Picker (Engine& e, int a, std::function<void()> ch) : engine (e), app (a), changed (std::move (ch))
{
    list = std::make_unique<List>();
    list->onToggle = [this] (const AppCap::Target& t, bool on) { toggle (t, on); };
    view.setViewedComponent (list.get(), false);
    view.setScrollBarsShown (true, false);
    addAndMakeVisible (view);
    refresh.onClick = [this] { reload(); };
    done.onClick = [this]
    {
        if (auto* box = findParentComponentOfClass<CallOutBox>()) box->dismiss();
    };
    addAndMakeVisible (refresh);
    addAndMakeVisible (done);
    reload();
}

Picker::~Picker() = default;

void Picker::toggle (const AppCap::Target& t, bool on)
{
    auto& v = engine.devices.apps[app].targets;
    v.erase (std::remove (v.begin(), v.end(), t), v.end());
    if (on) v.push_back (t);
    engine.updateAppSources();
    if (changed) changed();
}

void Picker::reload()
{
    const auto sessions = AppCap::listSessions();
    const auto& mine = engine.devices.apps[app].targets;
    std::vector<Row> rows;
    auto claimedBy = [this] (const String& exe, const String& path)
    {
        for (int b = 0; b < NumApps; ++b)
        {
            const auto& o = engine.devices.apps[b];
            if (b == app || ! o.on || o.sourceType != AppCap::SourceApps) continue;
            for (auto& t : o.targets) if (t.matches (exe, path)) return "on " + o.label;
        }
        return String();
    };
    for (auto& s : sessions)
    {
        if (s.pid == AppCap::selfPid()) continue;
        AppCap::Target t { s.exe, s.path };
        // one row per program (Chrome has many processes with sessions)
        auto same = std::find_if (rows.begin(), rows.end(), [&] (const Row& r) { return r.target == t; });
        if (same != rows.end()) { same->playing |= s.active; continue; }
        Row r;
        r.target = t; r.exe = s.exe; r.path = s.path; r.devices = s.devices.joinIntoString (", ");
        r.running = true; r.playing = s.active;
        r.icon = AppCap::iconFor (s.path, 32);
        for (auto& m : mine) if (m.matches (s.exe, s.path)) { r.checked = true; r.target = m; }
        r.note = claimedBy (s.exe, s.path);
        rows.push_back (std::move (r));
    }
    // picked apps that aren't running right now stay listed (and ticked), dimmed
    for (auto& m : mine)
    {
        const bool shown = std::any_of (rows.begin(), rows.end(), [&] (const Row& r) { return r.target == m; });
        if (shown) continue;
        Row r;
        r.target = m; r.exe = m.exe; r.path = m.path; r.checked = true;
        r.icon = AppCap::iconFor (m.path, 32);
        rows.push_back (std::move (r));
    }
    std::stable_sort (rows.begin(), rows.end(), [] (const Row& x, const Row& y) { return x.checked && ! y.checked; });
    const int listH = jmax (1, (int) rows.size()) * rowH;
    list->setSize (width - 12, listH);
    list->setRows (std::move (rows));
    setSize (width, 70 + jmin (listH, 7 * rowH) + 44);
    resized();
    repaint();
}

void Picker::paint (Graphics& g)
{
    g.fillAll (Theme::panel);
    auto r = getLocalBounds().reduced (12, 8);
    g.setColour (Theme::text);
    g.setFont (Style::display (16.0f));
    g.drawText ("APPS ON " + engine.strips[StripApp1 + app].label, r.removeFromTop (22), Justification::centredLeft);
    g.setColour (Theme::dim);
    g.setFont (Style::font (12.0f));
    g.drawFittedText ("Tick the apps this strip captures. They keep playing to your own speakers or headset; "
                      "VoxDeck taps each one directly, so A1 is off here by default.", r.removeFromTop (34), Justification::topLeft, 2, 0.9f);
    Style::well (g, view.getBounds().toFloat().expanded (2.0f), 6.0f);
}

void Picker::resized()
{
    auto r = getLocalBounds().reduced (6, 8);
    r.removeFromTop (62);
    auto buttons = r.removeFromBottom (30);
    r.removeFromBottom (8);
    view.setBounds (r);
    list->setSize (view.getMaximumVisibleWidth(), list->getHeight());
    done.setBounds (buttons.removeFromRight (90));
    buttons.removeFromRight (8);
    refresh.setBounds (buttons.removeFromRight (100));
}

void openPicker (Engine& engine, int app, Component& anchor, std::function<void()> changed)
{
    auto p = std::make_unique<Picker> (engine, app, std::move (changed));
    auto* top = anchor.getTopLevelComponent();
    CallOutBox::launchAsynchronously (std::move (p), top->getLocalArea (&anchor, anchor.getLocalBounds()), top);
}

Image renderPicker (Engine& engine, int app, LookAndFeel* lf)
{
    Picker p (engine, app, {});
    if (lf != nullptr) p.setLookAndFeel (lf);
    p.reload();
    auto img = p.createComponentSnapshot (p.getLocalBounds(), true, 1.0f);
    p.setLookAndFeel (nullptr);
    return img;
}
}
