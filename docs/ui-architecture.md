# VoxDeck UI architecture

## The problem it solves

Earlier builds grew a toggle for every pane: PLAYLIST, CHANNEL RACK and PLAY AREA keys, plus BROWSER, MIXER and FX keys. Any combination could be on at once. That made the app feel scattered: there was no obvious "home", panes fought for space, and two STOP ALL keys existed at the same time.

## The structure

```
+---------------------------------------------------------------------------+
| title bar: logo + wordmark (the only branding), window keys                |
| toolbar:  [MENU] transport | PAT SONG | TEMPO TAP | POS METRO | CPU/RAM    |
|                                    [MIX][BOARD][ARRANGE][FX]  [BROWSER][PLAY AREA] |
+---------------------------------------------------------------------------+
| MIXER DECK: hardware inputs | virtual inputs | hardware out                |
|             master section (A1 A2 B1 B2)                         [FOLD]     |
|   (folded: a thin bar with bus meters, MIXER, STOP ALL, MIC MUTE)          |
+-----------+---------------------------------------------------------------+
| BROWSER   | WORKSPACE, one primary area per mode                           |
| sidebar   |   MIX      the mixer deck at full height + FX inserts below    |
| (all      |   BOARD    channel rack / pads (+ Play Area drawer)            |
|  modes)   |   ARRANGE  playlist + channel rack docked (+ Play Area drawer)  |
|           |   FX       MIC and SOUNDS inserts side by side, full size      |
+-----------+---------------------------------------------------------------+
```

- **One mode at a time.** The mode switcher is a single row of tabs. Every mode has one obvious primary area; secondary panes dock in known places (the rack beside the playlist, the Play Area drawer at the bottom) and never overlap. The user can rearrange the dock from the panels' header keys: hide the rack or the playlist (hiding the playlist is the same as BOARD; with the rack hidden too the Play Area takes the middle), swap the rack to the left, or stack it above / below the playlist when there's height for both minimums (150 px playlist, 140 px rack). The mode tabs stay in sync: ARRANGE is lit whenever the playlist shows, BOARD otherwise, and pressing BOARD always brings the rack back.
- **The mixer deck is always the same thing in the same place.** MIX shows it tall. In every other mode it folds into a thin bar with bus meters, STOP ALL and MIC MUTE, so the important live controls are always one click away. FOLD / MIXER switch between the two.
- **The browser is a sidebar shared by every mode.** It's toggled with BROWSER or Alt+F8.
- **The Play Area is a drawer, not a view.** It slides up under BOARD and ARRANGE (PLAY AREA key or F7) because it's always used *with* something: a pad, a clip, the rack.
- **Keys:**

  | Key | Does |
  |---|---|
  | F5 | ARRANGE |
  | F6 | BOARD |
  | F7 | Play Area drawer |
  | F8 | FX |
  | F9 | MIX (again: back to ARRANGE) |
  | Alt+F8 | browser |
  | Space | play / stop |

## Visual rules

- **Grid:** 4 / 8 px rhythm. Panels have a 6 px inner gutter, 4 px between panes.
- **Panel headers:** the title on the left in the display face (Bahnschrift), actions on the right as hardware keys.
- **Keys:**
  - Rectangular hardware keys with a 2.5 px corner.
  - A lit state is a backlit legend, not a filled shape.
  - Tabs are flat with a lit underline.
  - Groups (transport, PAT/SONG) share borders.
- **Colour has meaning:** teal = A buses / "on" / VOX; amber = B buses / peaks / warnings; red = mute / danger.
- **One of everything:** one STOP ALL (on the deck or its folded bar), one logo (title bar), one tooltip style (smoked glass, title, LED rows).
- **Motion:**
  - Panes fade in (~170 ms) when a mode changes, and menus and tooltips fade in.
  - The drawer slides.
  - Nothing animates while another app is in front, and Reduce animations turns it all off.

## Skins

- `Theme` holds a swappable palette.
  - Studio and Classic differ only in the neutrals (bg, panels, wells, lines, text).
  - The LED colours keep their meaning.
- `Theme::tone()` turns hard-coded greys into the Classic blue-grey.
  - `Style::surface` / `brushed` / `screws` go flat in Classic.
  - Keys lose most of their bevel.
  - The deck uses denser strips and titled section frames.
- Switching is live:
  - The look-and-feel re-reads the palette.
  - `Theme::remapColours` walks every component (and every open window) and swaps colours that were captured with `setColour`.

## Feedback

- **Toasts** are one component at the bottom centre: info (teal), done (green), warning (amber), alarm (red). They're for things that just happened, not for hover help (that stays in the toolbar hint and the tooltips).
- **? / F1** opens the shortcut overlay. It's generated from the live hotkeys, so it always shows what's really bound.
- On a short window (under 800 px), leaving MIX folds the deck so the workspace isn't squeezed. F9 or MIXER brings it back.

## Persistence

The session's `UI` element stores `skin`, `introTick`, `funSounds`, `mode`, `deck` (deck unfolded outside MIX), `drawer`, `browser`, `rackW`, `drawerH`, `arrRack` / `boardRack` (the rack shown in ARRANGE / BOARD, default on), `rackPos` (0 right, 1 left, 2 below, 3 above) and `rackH` (stacked height). Sessions from older builds are mapped from their pane flags.
