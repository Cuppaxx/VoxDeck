# Tips & hints: one switchboard

Every tip, hint, coaching line, notice and toast goes through `Tips` (Source/Tips.h), so a user can switch each one off. This applies whichever branch the message comes from.

## How to show one

```cpp
// a tip with its own "HIDE THIS" + "TIPS..." links (shown only if allowed)
mainComponent.tip ("yeti-side-address", Tips::MicCoaching, "Speak into the side of the Yeti, not the top");

// your own UI (a banner, a wizard hint, a coach line): ask first, offer "Don't show again" yourself
if (Tips::get().allowed (Tips::PluginNotices, "needs-fl:" + pluginName)) { ... show it ...; }
Tips::get().dismiss ("needs-fl:" + pluginName);   // its "Don't show again"
mainComponent.openTipsSettings (Tips::PluginNotices);   // its "settings" link
```

- **Ids:** stable and lower-case-with-dashes. Per-instance tips put the thing in the id (`needs-fl:Gross Beat`), so dismissing one plugin's notice doesn't hide the others.
- **Feedback toasts:** `toast (text)` follows the Toasts category. Pass `essential = true` only for errors caused by what the user just did (an export that failed).
- **Never gate the feature itself.** Auto-level keeps leveling; only its notice asks `Tips`.

## Categories

| Category | Attribute | Safety | Examples |
|---|---|---|---|
| Tour & first-run | `tour` | | wizard hints, guided tour, welcome report, startup notices |
| Mic coaching | `micCoach` | | level / gain coach, auto-level notices, mic-specific tips |
| Mic safety | `micSafety` | yes | "you're talking while muted", clipping |
| Plugin notices | `plugins` | | "needs FL Studio: X", VST finder hints, plugins that didn't load |
| Routing warnings | `routing` | yes | feedback loop, interface gone, echo routes |
| Toasts | `toasts` | | saved, exported, mixer folded, interface back |
| Hover tooltips | `tooltips` | | rich hover help (plus the delay setting) |

- The master "Show tips" switch turns off every category except the safety ones.
- The safety categories have their own switches and are on by default. Settings shows "SAFETY WARNING OFF" in red when one is off.

Stored in the session:

```xml
<Tips all="1" tour="1" micCoach="1" micSafety="1" plugins="1" routing="1" toasts="1" tooltips="1" tooltipDelay="600" dismissed="a,b"/>
```

A missing element (older sessions) means everything on.

## Integration checklist (branches still to merge)

- **wizard-tour:**
  - Wizard and tour hints go through `Tips::TourFirstRun`, with ids per step (`tour:mixer`, `wizard:mic`...).
  - The tour's settings stop points at Menu > Tips & hints.
  - New tour targets: the DUCK key, Menu > Appearance, the ON AIR mic key, Mic channel, the A1 output pair (ASIO), BUFFER > driver panel.
- **extras:**
  - "Talking while muted" goes through `Tips::MicSafety` (`muted-talking`).
  - The level coach and auto-level notices go through `Tips::MicCoaching`.
  - The feedback-loop warning goes through `Tips::RoutingWarnings` (`feedback-loop`).
- **fx-suite:** calibration / gain coaching and mic-preset tips go through `Tips::MicCoaching` (`mic:<model>:<tip>`).
- **fruity-host:** "needs FL Studio: X" goes through `Tips::PluginNotices` (`needs-fl:<plugin>`).
- **VST finder hints:** `Tips::PluginNotices` (`vst-finder:<hint>`).
- **New tooltips:** they use the shared tooltip window, which already obeys the Hover tooltips switch and delay.
