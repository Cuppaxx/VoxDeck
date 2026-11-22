# FL Studio's own plugins

VoxDeck can't run FL Studio's native plugins (Parametric EQ, Soundgoodizer, Effector, Gross Beat, Edison and the rest), and it never loads their DLLs.

- **Why:** Image-Line has withdrawn its FL plugin SDK and never licensed it. A host for those DLLs would need those headers or a reverse-engineered interface, and Image-Line's EULA forbids reverse engineering.
- **What would change this:** written permission from Image-Line, with the SDK and its terms.

## What an FL project import does with them

- **VSTs inside FL** (the "Fruity Wrapper" slots) load directly, with FL's exact saved state, as before.
- **FL's native effects** become a bypassed slot named `needs FL Studio: <plugin>`, in the same place in the chain:
  - **What it keeps:** the plugin's FL data (FLP event 213) byte-for-byte, plus FL's on/off and mix.
  - **How it behaves:** it passes audio through untouched and can't be switched on. EDIT explains why.
  - **Saving:** it's saved with the chain (`<Slot kind="flnative">` with a `<FlNative plugin=".." enabled="..">` child holding the base64 data), so nothing is lost.
- **Effector** still comes in as the `EffectorLite` stand-in, switched off. The real Effector's FL data rides along on that slot in the same `<FlNative>` element.
- **Generators** (Channel Rack instruments) aren't imported. The importer reads mixer effects and sample channels only.

## Notes

- **Edison** stores its recorded audio in its plugin data, which can be megabytes (about 2.9 MB in FL SETTINGS.flp). The placeholder keeps all of it, so sessions that import it get bigger.
- **Selftest:** `--selftest` checks the round trip (`fl placeholders`): exact bytes, FL on/off and mix survive save/load, the slot stays bypassed, and audio passes bit-exact.
