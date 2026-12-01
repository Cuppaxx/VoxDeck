// VoxDeck.exe --selftest hotkeys <log>: the hotkey logic on a simulated keyboard (no real key is read or sent)
#include "Hotkeys.h"
#include <set>

using namespace juce;

int runHotkeySelfTest (const File& logFile)
{
    StringArray log;
    int fails = 0;
    auto out = [&] (const String& s) { log.add (s); logFile.replaceWithText (log.joinIntoString ("\r\n")); };
    auto check = [&] (bool ok, const String& what) { if (! ok) ++fails; out (String (ok ? "  ok    " : "  FAIL  ") + what); };
    enum { Esc = 27, Shift = 16, Ctrl = 17, PgDn = 34, End = 35, Down = 40, Num3 = 99, Num6 = 102, V = 86, X = 88 };
    auto hk = [] (int vk, bool c = false, bool s = false) { Hotkey k; k.vk = vk; k.ctrl = c; k.shift = s; return k; };

    struct Board   // a fresh simulated keyboard + hotkeys
    {
        std::set<int> keys;
        Hotkeys h { [this] (int vk) { return keys.count (vk) > 0; } };
        void press (int vk) { keys.insert (vk); poll(); }
        void release (int vk) { keys.erase (vk); poll(); }
        void tap (int vk) { press (vk); release (vk); }
        void poll (int n = 5) { for (int i = 0; i < n; ++i) h.poll(); }
    };

    out ("Plain hotkeys");
    {
        Board b; int n = 0, m = 0;
        b.h.add (hk (Num3), [&] { ++n; });
        b.h.add (hk (X, true), [&] { ++m; });
        b.press (Num3); b.poll (50);
        check (n == 1, "a press fires once, however long it's held (" + String (n) + ")");
        b.release (Num3); b.tap (Num3);
        check (n == 2, "a second press fires again (" + String (n) + ")");
        b.tap (X);
        check (m == 0, "Ctrl+X doesn't fire on X alone");
        b.press (Ctrl); b.tap (X); b.release (Ctrl);
        check (m == 1, "Ctrl+X fires");
        b.press (Shift); b.tap (Num3); b.release (Shift);
        check (n == 2, "a plain hotkey doesn't fire with Shift held (by design)");
    }
    {
        Board b; int plain = 0, ctrl = 0;
        b.h.add (hk (X), [&] { ++plain; });
        b.h.add (hk (X, true), [&] { ++ctrl; });
        b.press (Ctrl); b.press (X); b.release (Ctrl); b.poll(); b.release (X);
        check (ctrl == 1 && plain == 0, "Ctrl+X, letting go of Ctrl first: X's own hotkey doesn't fire too (" + String (plain) + ")");
    }
    {
        Board b; int a = 0, c = 0;
        b.h.add (hk (Num3), [&] { ++a; });
        b.h.add (hk (Num6), [&] { ++c; });
        b.keys = { Num3, Num6 }; b.poll();
        check (a == 1 && c == 1, "two keys in the same instant both fire");
    }

    out ("A key Windows thinks is stuck");
    {
        Board b; int fired = 0; Hotkey got; bool done = false;
        b.h.add (hk (Num6), [&] { ++fired; });
        b.keys.insert (PgDn); b.poll();
        b.tap (Num6);
        check (fired == 1, "other hotkeys work while Page Down is stuck");
        b.h.capture ([&] (Hotkey k) { got = k; done = true; });
        b.poll(); b.tap (V);
        check (done && got == hk (V), "a key can still be assigned");
    }
    {
        Board b; Hotkey got; bool done = false;
        b.keys.insert (PgDn);
        b.h.capture ([&] (Hotkey k) { got = k; done = true; });
        b.poll(); b.tap (Esc);
        check (done && ! got.isSet(), "Esc cancels the assignment");
    }
    {
        Board b; Hotkey got; bool done = false;
        b.keys.insert (PgDn);
        b.h.capture ([&] (Hotkey k) { got = k; done = true; });
        b.poll (50);
        check (! done, "the stuck key itself isn't taken as the new hotkey");
        b.release (PgDn); b.tap (PgDn);
        check (done && got == hk (PgDn), "...until it's let go and really pressed");
    }
    {
        Board b; int n = 0;
        b.keys.insert (PgDn);
        Hotkeys late { [&b] (int vk) { return b.keys.count (vk) > 0; } };   // VoxDeck starts with the key already stuck
        late.add (hk (PgDn), [&] { ++n; });
        for (int i = 0; i < 20; ++i) late.poll();
        check (n == 0, "a key that's stuck when VoxDeck starts doesn't fire its hotkey");
        b.keys.erase (PgDn); late.poll(); b.keys.insert (PgDn); late.poll();
        check (n == 1, "...and works once it's let go and pressed");
    }

    out ("Assigning a key");
    {
        Board b; int n = 0;
        b.h.capture ([&] (Hotkey k) { b.h.clear(); b.h.add (k, [&] { ++n; }); });   // what rebuildHotkeys does
        b.poll(); b.press (Num3); b.poll (20);
        check (n == 0, "the press that assigns a key doesn't also fire it (" + String (n) + ")");
        b.release (Num3); b.tap (Num3);
        check (n == 1, "the next press does");
    }
    {
        Board b; int old = 0;
        b.h.add (hk (V), [&] { ++old; });
        b.h.capture ([] (Hotkey) {});
        b.poll(); b.press (V); b.poll (10); b.release (V);
        check (old == 0, "assigning a key that already does something doesn't do it");
    }
    {
        Board b; int other = 0;
        b.h.add (hk (Num6), [&] { ++other; });
        b.h.capture ([] (Hotkey) {});
        b.tap (Esc); b.tap (Num6);
        check (other == 1, "after Esc the other hotkeys work again");
    }
    {
        Board b; int seen = 0;
        b.h.onCaptured = [&] (const Hotkey&) { ++seen; };
        b.h.capture ([] (Hotkey) {}); b.poll(); b.tap (Esc);
        b.h.capture ([] (Hotkey) {}); b.poll(); b.tap (End);
        check (seen == 1, "the assigned-a-key notice comes for a key, not for Esc (" + String (seen) + ")");
    }

    out ("Bindings rebuilt while a key is held");
    {
        Board b; int n = 0;
        std::function<void()> build = [&] { b.h.clear(); b.h.add (hk (Num3), [&] { ++n; build(); }); };
        build();   // a pad whose file won't play rebuilds the hotkeys each time it's triggered
        b.press (Num3); b.poll (30); b.release (Num3);
        check (n == 1, "an unplayable pad fires once per press (" + String (n) + ")");
    }
    {
        Board b; bool talking = false; int starts = 0;
        auto build = [&] { talking = false; b.h.clear(); b.h.addHold (hk (V), [&] (bool d) { talking = d; if (d) ++starts; }); };
        build();
        b.press (V);
        check (talking, "push-to-talk: down = talking");
        build(); b.poll();
        check (talking, "push-to-talk carries on when a sound is added while you're talking");
        b.release (V);
        check (! talking, "push-to-talk: up = silent");
    }

    out ("Push-to-talk");
    {
        Board b; bool talking = false;
        b.h.addHold (hk (V), [&] (bool d) { talking = d; });
        b.press (Shift); b.press (V);
        b.release (Shift); b.poll();
        check (talking, "talk key held, Shift let go: talking");
        b.press (Shift); b.poll();
        check (talking, "pressing Shift mid-sentence doesn't cut you off");
        b.release (V);
        check (! talking, "let go: silent, even with Shift held");
    }
    {
        Board b; bool talking = false;
        b.h.addHold (hk (V), [&] (bool d) { talking = d; });
        b.press (V);
        b.h.capture ([] (Hotkey) {});
        b.release (V);
        check (! talking, "letting go of the talk key while assigning another one closes the mic");
        b.press (V); b.poll (10);
        check (! talking, "picking the talk key itself doesn't open the mic");
        b.release (V); b.press (V);
        check (talking, "...the next press does");
    }

    out ("Play Area typing keyboard");
    {
        Board b; int n = 0; bool talking = false;
        b.h.add (hk (X), [&] { ++n; });
        b.h.addHold (hk (V), [&] (bool d) { talking = d; });
        b.press (V);
        b.h.suspended = true;
        b.press (X);
        b.release (V);
        check (! talking, "the talk key still releases");
        b.h.suspended = false;
        b.poll (10);
        check (n == 0, "a key pressed while it was on doesn't fire when it goes off");
        b.release (X); b.tap (X);
        check (n == 1, "the next press does");
    }

    out ("Numpad with NumLock off");
    check (hk (End).navigationWarning().contains ("Num 1") && hk (Down).navigationWarning().contains ("Num 2") && hk (PgDn).navigationWarning().contains ("Num 3"),
           "End / Down / Page Down explain themselves (" + hk (End).navigationWarning() + ")");
    check (hk (Num3).navigationWarning().isEmpty() && hk (V).navigationWarning().isEmpty() && Hotkey().navigationWarning().isEmpty(), "Num 3, a letter and no key don't");

    out (fails == 0 ? "HOTKEYS: ALL OK" : "HOTKEYS: FAIL (" + String (fails) + ")");
    return fails == 0 ? 0 : 1;
}
