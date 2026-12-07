# re/ -- reverse-engineering notes for the target client

Symbol maps, struct/offset tables, function prototypes, and the traps found hooking
the target client (`C:\Turbine\Asheron's Call\acclient.exe`). The bridge's readers,
hooks, and client calls (`bridge/src/`) are built on these notes.

## The target

- 32-bit x86 PE, linked **2015-06-12** (retail build `d:\ac1_acxp\...`), MSVC 7.0
  runtime. Graphics: Direct3D 9. Input: DirectInput8. Net: WSOCK32/UDP.
- **No ASLR**: fixed image base `0x400000`, so module-relative RVAs are stable
  (`VA = 0x400000 + RVA`). System DLLs (`d3d9.dll`, `dsound.dll`) move with Windows
  Update: never hardcode an address inside them; resolve at run time.
- `acclient.pdb` (29 MB) is from a **different (2013) build**: its GUID does not match,
  so its addresses are wrong, but class/method/struct **names and intra-object
  layouts are usable**.

## Address trust

- [`offsets/`](offsets/) -- Mattekar-owned notes, checked against the running 2015
  client or by disassembly of that exact binary (`struct-layouts.md` is the generated
  PDB dump); notes call out anything still unconfirmed. This is the source of truth
  where sources overlap.
- [`chorizite/`](chorizite/) -- broad secondary reference distilled from Chorizite
  (full symbol table + per-subsystem tables for the same build). **Read
  [`chorizite/README.md`](chorizite/README.md) first** for which Chorizite address is
  operative. Spot-verify a Chorizite address (prologue check) before hooking or calling
  it; when it disagrees with `offsets/`, trust `offsets/`.
- Before hooking or calling ANY address, read its first bytes and confirm the expected
  prologue; refuse on mismatch ([client-functions.md](offsets/client-functions.md),
  "Process rule").
- [`wire/`](wire/) -- game-message specifications for the native client core (ADR 0059),
  written from the retail unpack routines; the core's decoders implement them.

## Index of `offsets/`

| Note | Covers |
|---|---|
| [globals.md](offsets/globals.md) | Singleton globals, world lighting globals, input-idle auto-logout |
| [bridge-hot-path.md](offsets/bridge-hot-path.md) | Object-table walk, per-object transform/model/motion/animation, local player, input write-back |
| [struct-layouts.md](offsets/struct-layouts.md) | Generated cvdump struct tables (Position, Frame, CPhysicsObj, CObjectMaint, ...) |
| [client-functions.md](offsets/client-functions.md) | Movement/heading, SmartBox, landscape radius and texture detail, FPS throttle, frame loop and render bypass, appraise, combat, logoff, load-complete handshake |
| [camera.md](offsets/camera.md) | D3D VIEW decode, the d3d9 address trap, motion conventions |
| [render-depth-state.md](offsets/render-depth-state.md) | Retail depth/raster state and the EnvCell coplanar-wall rules |
| [d3d-lights.md](offsets/d3d-lights.md) | Retail room lighting, fixed-function device state and local lights |
| [object-selection-use.md](offsets/object-selection-use.md) | Select / use / examine chain, door flags |
| [move-to.md](offsets/move-to.md) | Player MoveToManager, target approach and movement completion |
| [ui-semantic-events.md](offsets/ui-semantic-events.md) | Combat notifications, health push, appraisal profile |
| [item-detail-appraisal.md](offsets/item-detail-appraisal.md) | Item spell list, armor-mod order, property ordinals, inscription |
| [item-examine-panel.md](offsets/item-examine-panel.md) | Retail examine panel order and formats, enchantment bitfields, activation skill |
| [inventory-wield.md](offsets/inventory-wield.md) | Inventory graph and wield placement |
| [external-container.md](offsets/external-container.md) | Ground-container session, Take, container graph |
| [vendor.md](offsets/vendor.md) | Vendor session, pricing, transactions |
| [trade.md](offsets/trade.md) | Secure trade session, item lists and accept state |
| [item-shortcuts.md](offsets/item-shortcuts.md) | Item shortcut bar and cooldowns |
| [action-bar.md](offsets/action-bar.md) | Combat-mode container, spell favorites, icons, cooldowns |
| [combat-bar.md](offsets/combat-bar.md) | Melee/missile power and height controls |
| [missile-wire.md](offsets/missile-wire.md) | Attack orders on the wire |
| [magic-cast.md](offsets/magic-cast.md) | CastSpell, cast orders, UI busy counter |
| [magic.md](offsets/magic.md) | Spellbook and active enchantments |
| [player-vitals.md](offsets/player-vitals.md) | Vitals chain and buffed maximum |
| [character-advancement.md](offsets/character-advancement.md) | Character sheet and XP/credit advancement |
| [player-options.md](offsets/player-options.md) | Player option snapshot and write sequence |
| [retail-keymap.md](offsets/retail-keymap.md) | Factory key bindings, the `.keymap` file format and where the client loads it |
| [retail-input-actions.md](offsets/retail-input-actions.md) | Dispatch of the retail client's keymap actions |
| [later-actions.md](offsets/later-actions.md) | Sit, animation emotes, text-emote candidates |
| [cursor-state.md](offsets/cursor-state.md) | Cursor enum, busy lifecycle, final-application boundary |
| [original-view-target-cursor.md](offsets/original-view-target-cursor.md) | Targeted-use cursor correlation |
| [selection-indicator.md](offsets/selection-indicator.md) | Retail selection-indicator placement rules |
| [radar.md](offsets/radar.md) | `gmRadarUI` contacts, coordinates, input contract |
| [world-map.md](offsets/world-map.md) | Map player marker and coordinate transform |
| [weather.md](offsets/weather.md) | Day groups, weather gate, realized sky array, sun and moons |
| [particles.md](offsets/particles.md) | Particle emitters, census, draw-owned inputs, blending |
| [objdesc-character-customization.md](offsets/objdesc-character-customization.md) | ObjDesc part swaps, palettes, texture changes |
| [sound.md](offsets/sound.md) | SoundManager entries, voice ring, dispatch, gates, egress |
| [d3dservice-api.md](offsets/d3dservice-api.md) | Decal D3DService marker API |
| [decal-live-reload.md](offsets/decal-live-reload.md) | Decal `Inject.dll` layout for hot reload |
| [decal-plugin-text.md](offsets/decal-plugin-text.md) | Decal Hotkey System text/IME probe layout |
| [decal-sidecar-service-lifecycle.md](offsets/decal-sidecar-service-lifecycle.md) | Decal sidecar graphics and hotkey service lifecycle |
| [utilitybelt.md](offsets/utilitybelt.md) | UtilityBelt startup dependencies, confirmations and client singleton reads |
| [utilitybelt-compatibility.md](offsets/utilitybelt-compatibility.md) | UtilityBelt sidecar compatibility allowlist |
| [chat.md](offsets/chat.md) | Chat receive leaves and send path |
| [link-status.md](offsets/link-status.md) | Connection state, packet loss, ping |
| [display-reset.md](offsets/display-reset.md) | Retail device-reset "Game Error" dialog: the unchecked display query and the bridge guard |
| [client-display-resolution.md](offsets/client-display-resolution.md) | Retail display-resolution changes through Device::ForceDisplayResolution |
| [client-dialogs.md](offsets/client-dialogs.md) | Client dialog creation through DialogFactory |
| [server-dialogs.md](offsets/server-dialogs.md) | Server popups and yes/no questions |
| [pointer-alignment.md](offsets/pointer-alignment.md) | Signed cursor alignment above 2 GiB (appraisal OUT OF MEMORY) and the bridge's mask fix |
| [intro-movies.md](offsets/intro-movies.md) | Intro-movie skip patch |
| [windowed-mode.md](offsets/windowed-mode.md) | Windowed-mode patch (display preferences) |
| [hidden-client.md](offsets/hidden-client.md) | Hidden-client patches (the legacy window never shows) |
| [multi-client.md](offsets/multi-client.md) | Running several retail clients on one machine |
| [pre-world-character-flow.md](offsets/pre-world-character-flow.md) | Roster, enter world, character generation, delete |
| [character-generation.md](offsets/character-generation.md) | Character-generation UI vtables |
| [barber.md](offsets/barber.md) | Barber controls, CharGenState, live preview and appearance submission |
| [fellowship.md](offsets/fellowship.md) | Fellowship model, actions, XP share |
| [allegiance.md](offsets/allegiance.md) | Allegiance tree and actions |
| [friends.md](offsets/friends.md) | Friends list and actions |
| [squelch.md](offsets/squelch.md) | Squelch table and actions |
| [contracts.md](offsets/contracts.md) | Contract tracker Abandon |
| [housing.md](offsets/housing.md) | House profile, ownership, payment, hooks, access |
| [book.md](offsets/book.md) | Book window, page state and actions |
| [minigame.md](offsets/minigame.md) | Chess board and gmMiniGameUI state |
| [crafting-salvaging-tinkering.md](offsets/crafting-salvaging-tinkering.md) | Salvage session, source-on-target use, confirmations |

## Toolchain

Provisioned by [`tools/fetch_tools.py`](tools/fetch_tools.py) into the gitignored cache
`re-tools/` (or `setup.bat --with-re`, ADR 0009): `cvdump.exe` (PDB -> type dump),
Ghidra with a portable JDK (`tools/ghidra_analyze.py`; project at
`re-tools/ghidra-proj`; headless analysis scripts in `tools/ghidra/`), and x64dbg.
Frida (`frida`, `frida-tools`) is pip-installed by the same `--with-re` group. Live
probes live in [`tools/frida/`](tools/frida/README.md) and run through the ac-bridge
`run_frida_probe` tool (the `frida-probe` skill). `assets/portal-space/` holds the
reconstructed portal-space tunnel mesh and swirl textures
([`chorizite/portal-space-render.md`](chorizite/portal-space-render.md)).

## Regenerating the struct layouts

```
py re/tools/dump_pdb.py "C:\Turbine\Asheron's Call\acclient.pdb" -o re-tools\pdb-types.txt
py re/tools/cvdump_structs.py re-tools\pdb-types.txt Vector3 Position Frame CPhysicsObj
```
