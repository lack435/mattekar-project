# Action bar: client-authored mode and spell favorites

2015 retail `acclient.exe`; used by `bridge/src/action_bar_capture.cpp`. Probe:
[`re/tools/frida/action_bar_probe.js`](../tools/frida/action_bar_probe.js)
(read-only). The melee/missile child is in [combat-bar.md](combat-bar.md).

Mattekar mirrors the retail action bar without inventing equipment rules or a second
spell-favorites database. The action bar is one mutually exclusive container:

| Combat mode | Value | Current retail child | Mattekar presentation |
|---|---:|---|---|
| Peace | `1` | none | hidden (`0`) |
| Melee | `2` | panel id `17`, `gmCombatUI` | melee bar (`1`) |
| Missile | `4` | panel id `17`, `gmCombatUI` | missile bar (`2`) |
| Magic | `8` | panel id `22`, `gmSpellcastingUI` | spell bar (`3`) |

Melee and missile share the retail combat child; `ClientCombatSystem::combatMode`
distinguishes them, so the snapshot carries both an active mode and a presentation
kind. Requesting magic without a casting implement reverts to peace: publish the
client's resolved mode/panel; never infer a bar from inventory in UE. The inventory
quickslot bar is separate ([item-shortcuts.md](item-shortcuts.md)).

## Container and child selection

`UIElementManager*` is the global at RVA `0x43E03C`. Its element list is a
`SmartArray<UIElement*, 1>` at `+0x14` (`data +0x00`, `num +0x08`), holding one
`gmFloatyCombatPanelUI`:

- derived vtable RVA `0x3BDC98` (base `gmCombatPanelUI` vtable RVA `0x3C5FB8`;
  accept either complete signature)
- `gmCombatPanelUI::m_childrenInfoArray` at `+0x5FC`
- `gmCombatPanelUI::m_currentlyShownPanel` at `+0x608`
- `gmCombatPanelUI::m_pDefaultPanel` at `+0x60C`

Each 12-byte child record is `{ UIElement* child, uint32 panel_id, bool
should_be_default, pad[3] }`:

| Index | Panel id | Child vtable RVA | Type |
|---:|---:|---:|---|
| 0 | 17 | `0x3B9770` | `gmCombatUI` |
| 1 | 22 | `0x3B7298` | `gmSpellcastingUI` |

Fail closed if the two-child/panel-id layout does not match.

### Combat mode

`ClientCombatSystem*` is the global at RVA `0x47166C`; the current `COMBAT_MODE` is
the `uint32` at `+0x1C` (`NONCOMBAT = 1, MELEE = 2, MISSILE = 4, MAGIC = 8`).

## Spell tabs and ordered favorites

`CPlayerSystem*` is the global at RVA `0x47119C`. The player module begins at
`+0x30`; after its four-byte `Interface` base, `PlayerModule::favorite_spells_`
begins at `CPlayerSystem +0x3C`: eight ordered `PackableList<uint32>` values of 16
bytes each:

```text
+0x00 PackObj/vtable
+0x04 head
+0x08 tail
+0x0C count
```

Each node is 12 bytes: spell id `+0x00`, next `+0x04`, previous `+0x08`, in the
client-authored slot order. `SpellCastSubMenu::AddFavorite` has no hard maximum (the
native list scrolls), so the fixed-capacity protocol (256 favorites) publishes
source and copied counts plus a TRUNCATED flag rather than claiming a game limit.

### Active tab and selected spell

`gmSpellcastingUI` is 1800 bytes. Its eight 28-byte `SpellCastSubMenu` values begin
at `+0x628`:

```text
+0x00 ItemListDragHandler
+0x04 UIElement_ItemList* spell_item_list
+0x08 UIElement* spell_tab_element
+0x0C uint32 selected_spell_id
+0x10 uint32 num_spells
+0x14 int32 tab_index
+0x18 bool endowment_selected
```

The active-tab getter at RVA `0x0C6500` is a pure field switch: tab view at
`gmSpellcastingUI +0x5FC`, selected element id at `tab_view +0x6D8`:

- `0x100000AA` through `0x100000B0` -> tabs 0 through 6
- `0x100005C3` -> tab 7
- anything else -> tab 0 in retail; the bridge marks the snapshot invalid instead

Per-tab selection comes from the submenu, not `ClientMagicSystem +0x18` (the magic
system's transient cast selection).

## Quickslots, selection, and casting

- `ClientCombatSystem` dispatches twelve magic quickslot commands, element ids
  `0x10000065` through `0x10000070`, to slot indexes 0 through 11 (input-addressable
  indexes, not a default-key mapping).
- `SpellCastSubMenu::UpdateShortcutOverlays` labels only indexes 0-8 (`-1`, no
  overlay, for 9+); do not manufacture labels for 9-11.
- `gmSpellcastingUI::RecvNotice_CastQuickslotSpell` (RVA `0x0C84A0`) reads the open
  submenu, resolves the item at the index, makes it the selection, refreshes the
  tooltip/endowment state, and calls `gmSpellcastingUI::Cast`.
- Retail single-click calls `SpellCastSubMenu::SetSelected` (RVA `0x0C66F0`) and does
  not cast; double-click calls `gmSpellcastingUI::Cast` (RVA `0x0C6C40`), which reads
  the active selection before the safe cast path ([magic-cast.md](magic-cast.md)).
  Mattekar mirrors that split, so a player can preselect during a cast animation.
- Bridge inputs: `selected_spell_id` / `select_spell_seq` for selection;
  `favorite_cast_spell_id` / `favorite_cast_seq` for double-click and quickslot
  casts. The bridge casts only after native selection succeeds, so a stale UE tab
  snapshot fails closed. Empty and truncated slots do nothing. Favorite editing
  goes through the client's own calls ("Editing favorites", below).

## Editing favorites

Retail has no in-place replace: each tab is an ordered list. A drop on bar item `i`
inserts before `i`; a spell the tab already holds moves (it is removed first, so an
old index below the target lands at target - 1); a drop on the background appends.
The bridge (v112, `AcBridge_TickSpellFavoriteOperations`) makes one of these calls on
the EndScene thread:

| Function (RVA) | Prologue (checked) | Prototype and effect |
|---|---|---|
| `gmSpellcastingUI::AddSpellShortcut` `0x0C7F10` | `8b 44 24 0c 8b 54 24 04 56 8b f1` | `void __thiscall(gmSpellcastingUI*, uint32 spell, int32 pos, bool allowReplace)`, `ret 0Ch`. Retail's drop path (`HandleDropRelease` `0x0C8520`) passes `allowReplace = true`. Gets the open tab, runs `SpellCastSubMenu::AddFavorite` (`0x0C7C50`), refreshes the endowment icon and cast tooltip. |
| `SpellCastSubMenu::RemoveSpellFromMenu` `0x0C74E0` | `8b 44 24 04 85 c0 57 8b f9` | `int __thiscall(SpellCastSubMenu*, uint32 spell)`, `ret 4`: the old index or -1. |
| `UIElement::GetAttribute_Int` `0x060B30` | `83 ec 0c 8b 01 53 56 8b 74 24 18` | `bool __thiscall(UIElement*, uint32 attr, int32* out)`, `ret 8`; a getter. |

`AddFavorite` inserts through `UIElement_ItemList::InsertSpellShortcut` (`0x0E4E40`),
which returns NO item (and `AddFavorite` then sets a tooltip on it) only when the
list's last slot is not an empty slot AND its attribute `0x10000015` is not -1. The
bridge refuses a PLACE (UNAVAILABLE) unless the item list (`submenu +0x04`, slot count
`+0x610`) has more slots than spells or that attribute reads -1. The events it sends:
`CM_Character::Event_AddSpellFavorite` `0x2A1D90` `(spell, pos, tab)` (GameAction
`0x1E3`) and `Event_RemoveSpellFavorite` `0x2A26B0` `(spell, tab)` (`0x1E4`). ACE never
acknowledges either; it ignores a tab > 7, an unknown spell or one already in the tab,
and clamps the position, so the bridge checks the spell is learned
(`AcBridge_IsSpellLearned`, the player's `CACQualities +0x6C` spellbook) first.

Live proof, 2026-10-01 (`re/tools/frida/spell_favorite_probe.js` and
`spell_favorite_slots_probe.js`; +Rethree in magic stance, tab 0 with 23 favorites, spell
`0x6` Heal Self I learned and not on the tab; one call per EndScene):

- Both prologues matched. Every call changed the list synchronously (read back in the
  same EndScene) and kept `num_spells == count`; the item list held one more slot than
  spells while the bar was shown (24/23, then 25/24).
- `AddSpellShortcut(0x6, 0)`: index 0, count 24, `selected_spell_id == 0x6` (a drop
  selects the spell, as retail's does).
- `AddSpellShortcut(0x6, 3)` with it at 0: index 2 (the move adjustment), count 24.
- `RemoveSpellFromMenu(0x6)`: returned 2, count 23, selection cleared to 0.
- `AddSpellShortcut(0x6, 23)` (== count) and `(0x6, -1)`: both appended at 23.
- A graceful relog (log off, enter) kept the last edit: `0x6` at index 1 of 24. After
  the relog the shown tab had no trailing empty slot until magic stance (24/24 in
  peace, 25/24 in magic); `GetAttribute_Int(0x10000015)` read -1 on all eight tabs.
- Frida does not fire listeners for calls made inside another listener, so the event
  arguments were observed by the probe's default observe-only mode while the ported
  bridge made the calls (UE `ac.ActionBar.SpellDrag`, same session): a move of `0x2`
  from index 4 to before 1 sent `Event_RemoveSpellFavorite(0x2, 0)`, then
  `InsertSpellShortcut(pos 1)` returned an item, then `Event_AddSpellFavorite(0x2, 1, 0)`
  (bridge ack APPLIED, index 1); a drag off sent `Event_RemoveSpellFavorite(0x2, 0)`; an
  append at 24 (== count) inserted at 24 (item returned) and sent
  `Event_AddSpellFavorite(0x2, 24, 0)`. No insert returned a null item.
- Bridge path, live in PIE (v112): insert at index 2, a move left (2 -> 0) and right
  (0 -> before 4, landing at 3), a drag off (removed), Escape (nothing sent), a drop in peace
  (refused in UE, nothing sent), each acked APPLIED within one client frame; the last edit
  survived a graceful client close and relaunch.

## Dropping on a tab number

`gmSpellcastingUI::HandleDropRelease` (`0x0C8520`, static analysis) takes a spell released
anywhere on the bar outside the open tab's item list: on the bar's background it is
`AddSpellShortcut(spell, -1, true)` (an append to the open tab); on a tab's button (any
submenu's `+0x08 spell_tab_element`, open or not) it is a direct call on THAT tab's submenu,
then the two refreshes. It never opens the tab.

| Function (RVA, trust) | Prologue (checked) | Prototype and effect |
|---|---|---|
| `SpellCastSubMenu::AddFavorite` `0x0C7C50` (static analysis; disassembled live) | `81 ec 34 01 00 00 53 55 56 57` | `void __thiscall(SpellCastSubMenu*, uint32 spell, int32 pos, bool allowReplace)`, `ret 0Ch` (first `ret` at `0x0C7D19`). With `allowReplace` false a spell already in the tab is left alone; true removes it first (a move). Inserts through that submenu's own item list, bumps `num_spells`, then with `pos == -1` passes the NEW count to `AddSpellToPlayerModule` (PlayerModule list + `Event_AddSpellFavorite(spell, count, tab)`), and selects the spell on that submenu. |

Retail's drop on a tab button is `AddFavorite(&subMenus[tab], spell, -1, true)`, then
`UpdateEndowmentIcon` and `UpdateCastButtonTooltip` on the spell UI. Retail's drag off the bar
lifts the spell off its list at drag start (`RecvNotice_ItemListBeginDrag`, `0x0C7F50`, static analysis only:
`RemoveSpellFromMenu` on the source submenu), so a bar spell dropped on another tab moves.

Live proof, 2026-10-01 (`re/tools/frida/spell_tab_append_probe.js`; +Rethree in magic stance,
tab 0 open with 23 favorites, tab 2 empty, tab 7 holding `0xA54`; one call per EndScene):

- All prologues matched (AddFavorite, RemoveSpellFromMenu, the two refreshes, GetAttribute_Int).
- `AddFavorite(tab 2, 0x6, -1, true)`: tab 2 went 0 -> 1 (`[0x6]`, `num_spells` 1, its selection
  `0x6`), tab 0 kept its 23 in order and stayed open (page id unchanged), its selection 0.
- `AddFavorite(tab 7, 0x6, -1, true)`: `[0xA54, 0x6]`, appended last.
- A closed tab's item list has no trailing empty slot (1 slot for 1 spell; the open tab 24 for
  23), but `GetAttribute_Int(0x10000015)` reads -1 on it too, so the insert returns an item.
- `RemoveSpellFromMenu` on the closed submenu removed it again (returned the old index).
- A graceful relog (log off, enter) kept `0x6` on tab 2.
- Event arguments, observed with the probe's listeners while the bridge (v119 `APPEND_TO_TAB`)
  made the call: `AddFavorite(submenu tab 2, 0x5, -1, 1)`, `InsertSpellShortcut(pos -1)`
  returned an item, then `Event_AddSpellFavorite(0x5, 2, 2)`: spell, the tab's new count (ACE
  clamps a position past the end to an append), the target tab. Bridge ack APPLIED, index 1,
  count 2.

## Selecting a tab

Retail has no "open tab N" method on `gmSpellcastingUI`. A click on a tab number is
handled by the tab view itself: `UIElement_Panel::ListenToElementMessage` (RVA
`0x06C370`) passes the clicked tab button's element id to `UIElement_Panel::OpenTab`.
The keyboard notices make the same call and then refresh the cast state:

| Function (RVA, trust) | Prologue (checked) | Prototype and effect |
|---|---|---|
| `UIElement_Panel::OpenTab` `0x06C110` (Chorizite entrypoint; disassembled live) | `53 57 8b 7c 24 0c 33 d2 8b c7 f7 b1 5c 06 00 00` | `bool __thiscall(UIElement_Panel*, uint32 tabButtonId)`, `ret 4`. Looks the id up in the panel's tab hash (`+0x654`, buckets `+0x65C`); false and nothing changes when it is not a tab. Otherwise shows the page through `UIElement_Panel::Update` (`0x06BFF0`), which only toggles child visibility: no network call. |
| `gmSpellcastingUI::UpdateEndowmentIcon` `0x0C6D10` (Chorizite; live) | `81 ec 30 01 00 00 55 56 8b f1` | `void __thiscall(gmSpellcastingUI*)`, `ret`. |
| `gmSpellcastingUI::UpdateCastButtonTooltip` `0x0C7620` (Chorizite; live) | `81 ec a8 00 00 00 56 8b f1` | `void __thiscall(gmSpellcastingUI*)`, `ret`. |

The tab view is the `UIElement_Panel*` at `gmSpellcastingUI +0x5FC`; `+0x6D8` is the open
page id (the active-tab getter's input) and `+0x6DC` the open tab button id. Button ids, from
`gmSpellcastingUI::GetNextTabID` (`0x0C6400`) and `GetPrevTabID` (`0x0C6480`): tabs 0-6 are
`0x100000A3` through `0x100000A9`, tab 7 is `0x100005C2`. Next wraps 7 -> 0 and previous
0 -> 7.

`RecvNotice_FirstSpellTab` (`0x0C8330`) is exactly `OpenTab(spellUi+0x5FC, 0x100000A3)`, then
`UpdateEndowmentIcon(spellUi)` and `UpdateCastButtonTooltip(spellUi)` (its `this` is the
notice interface at `spellUi +0x5F8`). `Next`/`Prev`/`LastSpellTab` (`0x0C7FD0`, `0x0C8010`,
`0x0C8360`) differ only in the id they open. The bridge makes the same three calls.

**Keys.** `ClientCombatSystem::HandleMagicAction` (`0x16B420`) maps input actions
`0x10000063` PrevSpellTab, `0x10000064` NextSpellTab, `0x10000104` FirstSpellTab and
`0x10000105` LastSpellTab to those notices. `ClientCombatSystem::OnAction` (`0x16E640`)
calls it only when `combatMode == 8`, so retail's tab keys do nothing out of magic stance.
The live client's key map (its `CInputMap` mapping nodes, `{key, ofs, meta, ?, next, prev,
action}`, with the meta-key list giving Shift `0x80000000`, Ctrl `0x40000000`, Alt
`0x20000000`) binds PrevSpellTab = Insert, NextSpellTab = Page Up, FirstSpellTab =
Ctrl+Insert, LastSpellTab = Ctrl+Page Up (and CastCurrentSpell = End, Prev/NextSpellSelection
= Delete/Page Down). That is the test client's live map; the DAT's default map was not read
separately.

Live proof, 2026-10-01 (`re/tools/frida/spell_tab_probe.js`; +Rethree in world, tab 0 with
23 favorites and tab 7 with 1; one call sequence per EndScene):

- All three prologues matched.
- In magic stance, tabs 1, 2, 4, 5, 6, 7, 0, 3 in turn: every `OpenTab` returned true and the
  open tab changed in the same EndScene (page and button ids, the submenu's `tab_index` and
  `num_spells` all followed: 0 spells on tabs 1-6, 1 on tab 7, 23 on tab 0). The selection
  stayed 0. `read_action_bar` then published `active_tab 3` (seq 92 -> 110).
- In peace the same call also opened the tab (3 -> 2) and nothing faulted. Retail never makes
  it there (the keys are gated and the bar is hidden), so the bridge refuses out of magic stance.
- Not a server event: `OpenTab`'s only callee is `UIElement_Panel::Update`, and ACE has no
  tab GameAction. A relog was not tried, so whether the client restores the last tab on
  login was not checked.

## Split spell bars (#2590)

The Split spell-bar mode edits and casts from tabs that are not retail's open tab. Probe:
[`re/tools/frida/spell_split_probe.js`](../tools/frida/spell_split_probe.js) (one stage per run,
on the render thread; a mutating stage then reads every tab back that frame, the next frame and
2.5 s later; the `read` stage takes one snapshot). A place or move first checks the target list
takes an insert (slots > count or fill attribute -1), before the move's remove.
Its pump is `Interceptor.replaceFast` on the resolved EndScene (cast.js's pattern), not an
attach listener, so its observers (`Event_AddSpellFavorite`, `Event_RemoveSpellFavorite`,
`InsertSpellShortcut`, the `Proto_UI::SendToWeenie` order funnel, the `CM_Magic` cast events)
see the probe's own calls. Besides the functions in the tables above it calls:

| Function (RVA, trust) | Prologue (checked) | Prototype and effect |
|---|---|---|
| `SpellCastSubMenu::SetSelected` `0x0C66F0` (Chorizite; live, nop padding before) | `56 8b f1 8b 46 04 8b 88 10 06 00 00 57` | `void __thiscall(SpellCastSubMenu*, uint32 spell)`. Sets that submenu's `selected_spell_id` (`+0x0C`); works on the open submenu. |
| `ClientMagicSystem::CastSpell` `0x168DE0` (Chorizite; live, nop padding before) | `81 ec 48 01 00 00 53 56 8d 4c 24 30` | `void __cdecl(uint32 spell, bool targetIsSelected)` (static). The bridge's v26/v34 cast call. |

Live proof, 2026-10-04 (+Rethree in magic stance, tab 0 open with 29 favorites, tab 1 with 5,
tab 3 with 2, tab 7 with 1; spell `0x6` Heal Self I on tab 0 only):

- **Place on a closed tab at an explicit position.** `AddFavorite(&subMenus[1], 0x6, 2, true)`
  with tab 0 open: `InsertSpellShortcut(pos 2)` returned an item, then
  `Event_AddSpellFavorite(0x6, 2, 1)` and order `0x1E3 (0x6, 2, 1)`; tab 1 became
  `[0x58D, 0x5, 0x6, 0x4FE, 0x492, 0x488]` (`num_spells` 6) in the same frame, tab 0 stayed open
  and unchanged. The target submenu's selection became `0x6` (the open tab's did not change).
  After a relog every closed tab's item list had NO trailing empty slot (slots == count, 1 for
  an empty tab) and `GetAttribute_Int(0x10000015)` read -1 on all eight, so the insert still
  returns an item: `AddFavorite(&subMenus[7], 0x6, 0, true)` gave `[0x6, 0xA54]` and order
  `0x1E3 (0x6, 0, 7)`. Earlier in the same session (before a relog) the closed lists had 13
  slots; the capacity guard is the fill attribute, not the slot count.
- **Cross-tab move in one EndScene.** `RemoveSpellFromMenu(&subMenus[1], 0x6)` (returned 2) then
  `AddFavorite(&subMenus[3], 0x6, 1, true)`: order `0x1E4 (0x6, 1)` then `0x1E3 (0x6, 1, 3)`, in
  that order, within 1 ms. Tab 1 back to its 5 (selection cleared), tab 3
  `[0x1407, 0x6, 0x5D5]` (selection `0x6`).
- **Server round trip.** A graceful relog (log off, enter) after both edits read tab 1 as its
  original 5 and tab 3 as `[0x1407, 0x6, 0x5D5]`: ACE honours the explicit position on a closed
  tab and applies the remove and the add in order. Nothing changed between the next frame and
  2.5 s later (ACE sends no echo or correction). Per-tab selections are not persisted.
- **Tab switch + cast in one EndScene.** With tab 0 open: `OpenTab(tabView, 0x100000A4)`
  (true, tab 1 open), `UpdateEndowmentIcon`, `UpdateCastButtonTooltip`,
  `SetSelected(&subMenus[1], 0x58D)` (selection read back `0x58D`), then
  `CastSpell(0x58D, false)` (no object selected): `CM_Magic::Event_CastTargetedSpell(0x50000016,
  0x58D)` and order `0x4A (player iid, 0x58D)` in the same frame, about 1 ms after the frame
  started (a self spell goes out as a targeted cast at the player). The server accepted it
  (Focus Self I, 1800 s, appeared on `read_magic`); `read_action_bar` then published
  `active_tab 1` with tab 1's selection `0x58D`. `ClientMagicSystem +0x18` stayed 0. The
  on-screen endowment icon was not captured; the refreshes are the same two calls retail's tab
  keys make.
- Restoring took `RemoveSpellFromMenu` on closed tabs 7 and 3 (orders `0x1E4 (0x6, 7)` and
  `(0x6, 3)`), `OpenTab(0x100000A3)` and `SetSelected(&subMenus[0], 0xA98)`; a second relog read
  all eight lists exactly as before the run.
- Gotcha: the first `set_combat_mode magic` after `enter_world` did not take twice (the stance
  stayed 1); a second request did.

So all three mechanisms are native calls on a submenu the bridge already locates: a PLACE on any
tab (with an atomic remove from a source tab first) needs no tab switch, and a cast from a
non-open tab is OpenTab + the two refreshes + SetSelected + CastSpell, which fits one EndScene.

The bridge port is v133 `PLACE_IN_TAB` (`TickSpellPlaceInTab` in `action_bar_capture.cpp`,
policy in `bridge/src/spell_favorite_channel.h`): it reads the open tab, the target and the
source, decides every refusal (stale count, not on the source, already on the target, not
learned, the target's insert guard) before any call, then makes `RemoveSpellFromMenu` on the
source, `AddFavorite(&subMenus[tab], spell, pos, true)` with the position clamped to the
target's count, and the two refreshes, and post-checks both lists and that the open tab did not
move.

## Endowment (#3209)

A wielded caster whose Use casts a spell (its `PublicWeenieDesc._spellID`) shows on retail's spell
bar as one more icon beside the open tab's favorites: the spell's icon under, the caster's drag icon
over it, and the item's name, spell name and casting instruction as its tooltip. `gmSpellcastingUI` keeps it:

```text
+0x61C bool   m_endowmentPresent
+0x620 uint32 m_endowmentItemID   (0: none)
+0x624 uint32 m_endowmentSpellID
SpellCastSubMenu +0x18 bool m_endowmentSelected   (one per tab)
```

- `UpdateEndowmentIcon` (`0x0C6D10`) finds the player's held-slot item (location `0x1000000`), takes
  it when it is a caster (ITEM_TYPE bit 15) with a nonzero `_spellID`, and otherwise clears both ids
  and the open tab's flag. With no favorite selected on the open tab it selects the endowment there.
- A click on the icon (element `0x100000B1`, message 7) sets the open tab's `m_endowmentSelected`,
  then `SetSelected(submenu, 0)` and the two refreshes; message 10 (double-click) is `Cast`; message
  8 examines the item. A favorite's `SetSelected(submenu, spell)` clears the flag.
- `Cast` (`0x0C6C40`) with the open tab's flag set and an item calls
  `ItemHolder::UseObject(item, 1, 1)`: the last argument skips `ItemHolder_DetermineUseResult`, which
  answers 2 for a worn item (a double-click's Use takes it off), and the middle one sends a targeted
  spell at the selected object (`TargetCompatibleWithObject`, then `UseWithTargetEvent`) instead of
  entering target mode. The spell-selection keys put the endowment before the tab's first spell.

Live proof, 2026-10-18 (+Re, magic stance, Society Wand Of Fire `0x80002F75` wielded; probe
`re/tools/frida/endowment_probe.js`): retail had already filled `0x80002F75` / spell `0x51` (Flame
Bolt II) and selected it on tab 0, whose favorites had no selection; `SetSelected(&subMenus[0],
0xA97)` cleared the flag; the click sequence set it again. With Dire Mattekar selected, `Cast` gave
"Using the Society Wand Of Fire with the Dire Mattekar" then the server's "resists your spell", and
the wand stayed wielded. The Staff of Clarity (wcid 9491) has no Spell DID in ACE's data, so it shows
no endowment. Prologues: `UseObject` `81 ec 9c 00 00 00 53 55`; `Cast` `81 ec 94 00 00 00 56 e8`.

The bridge port is v146 (`bridge/src/spell_endowment.cpp`, policy in `spell_endowment_policy.h`):
it publishes the three fields and each tab's flag with the spell's metadata, and applies UE's
SELECT (the click sequence on the open tab) and CAST (`UseObject(item, 1, 1)`, refused unless the
item is the endowment now and the spell bar shows).

## Spell metadata and icons

`ClientMagicSystem*` is the global at RVA `0x47144C`. Its spell table pointer is at
`+0x10`. `CSpellTable` uses buckets at `+0x40`, bucket count at `+0x44`, and nodes
with `CSpellBase` data at `+0x08` and next at `+0x98`.

| `CSpellBase` offset | Field |
|---:|---|
| `+0x04` | name PString |
| `+0x08` | description PString |
| `+0x0C` | school |
| `+0x10` | icon data id (a real `0x06` texture DID) |
| `+0x14` | category |
| `+0x18` | bitfield |
| `+0x1C` | base mana |
| `+0x2C` | power |
| `+0x70` | recovery interval |
| `+0x7C` | display order |
| `+0x80` | target type |

AC PString bytes are nibble-swapped: decode with `((byte >> 4) | (byte << 4)) & 0xFF`.
Runtime state carries the icon DID (datpipe exports the used icon DIDs and a
DID-to-UE-asset manifest), not a texture name or placeholder.

### Retail icon composition

`ClientMagicSystem::CompositeSpellIcon` (RVA `0x1682F0`) builds
the 32x32 icon in four steps:

1. **Level bubble.** `CSpellBase::InqSpellFormula` (RVA `0x197E20`) fills a `SpellFormula`, and
   `SpellFormula::GetPowerLevelOfPowerComponent` (RVA `0x1BDA10`) gives its scarab level (1-10).
   `GetByEnum(level, 0x10000006)` maps it through DidMapper `0x2500000A`:

   | Scarab | Bubble |
   |---|---|
   | 1 | `0x060013F4` |
   | 2 | `0x060013F5` |
   | 3 | `0x060013F6` |
   | 4 | `0x060013F7` |
   | 5 | `0x060013F8` |
   | 6 | `0x060013F9` |
   | 7 | `0x060013F6` |
   | 8 | `0x06001F63` |
   | 9 | `0x060013F6` |
   | 10 | `0x060067A6` |

2. **Icon.** The raw spell icon DID is alpha-blended over the bubble.
3. **White fill.** Every exact opaque white pixel (`0xFFFFFFFF`) takes the same pixel of a fill
   texture (DidMapper `0x2500000B`): `0x06004C3E` (red) when the bitfield has `0x10` (Reversed),
   else `0x06004C3F` (near-black). `0x10` selects the fill only; it adds no overlay.
4. **Corner mark** (DidMapper `0x2500000B`): `0x060030D7` for a Fellowship spell (`0x2000`), else
   `0x060013F3` for a SelfTargeted one (`0x8`), else none.

The scarab level is not `CSpellBase.power` nor the spell level parsed from the name (power 300 ->
scarab 8; a level VII spell is scarab 8, a level VIII spell scarab 10), so the bridge publishes it:
`AcActionBarSpell::icon_power_level` on the action bar and, since protocol v125,
`AcMagicSpell::scarab_level` on the magic snapshot (`AcMagicSpell::icon_power_level` is the spell
level I-VIII; see [magic.md](magic.md)).

Mattekar composes the same layers in UE (`AcSpellIconArt`, #2334): datpipe bakes the white fill
into the spell corpus (variant 0 the near-black fill, variant 1 the red fill for icons a Reversed
spell uses), and the bubbles and marks ride the same corpus at variant 0. `SpellArt` returns the
bubble as the item art's Backdrop, the filled icon as its Base and the mark as its Overlay; the
spell bar, the spellbook and Effects rows and a spell drag show it, and an item tooltip's spell
row shows the filled icon alone. Every spell, Reversed or not, takes its icon by the Interface Art
rendition and its fallbacks (#7821). Only the Classic icon carries the red fill. Over a Restored or
Remastered icon a Reversed spell draws the red rim instead: retail's red fill traced round the icon's
outline by `M_ItemEffectRim` (`UAcActionBarDomain::ResolveSpellIconRim`; the fill texture comes from
the item icon corpus). Under Restored the bubble and mark stay Classic; under Remastered they are
authored icons too (art-lab `batch-111-spell-chrome`, resolved by `UAcActionBarDomain::ResolveSpellChrome`).

## Cooldowns

The local player's iid is `CPlayerSystem +0x1E8`. Resolve its weenie through
`CObjectMaint*` (global RVA `0x442ADC`), then:

```text
ACCWeenieObject +0x14C -> CACQualities*
CACQualities +0x70 -> CEnchantmentRegistry*
CEnchantmentRegistry +0x0C -> PackableList<Enchantment>* cooldown list
```

Each 88-byte node holds an 80-byte `Enchantment`, next at `+0x50`:

```text
+0x04 uint32 enchantment_id
+0x18 double start_time
+0x20 double duration
```

`CEnchantmentRegistry::OnCooldown` (RVA `0x195230`) matches
`(enchantment_id & 0xFFFF) == spell_id` and computes
`remaining = start_time + duration - Timer::cur_time` (`Timer::cur_time` is the
double at RVA `0x4379A8`). **The retail getter removes an expired node as a side
effect; do not call it.** Walk the list read-only, clamp remaining to zero, and
publish duration/remaining for matching favorites.

## Capture rules

- Capture under the render-thread frame pump with bounded, guarded reads.
- Revalidate the complete container signature before trusting the active child.
- Publish INVALID on missing/faulted client state; never infer mode from equipment.
- Preserve eight tab lists and their order, active tab, per-tab selected spell,
  metadata, icon DID, and cooldown state.
- Each bounded list walk must match its declared count: publish INVALID on early
  termination/cycles; carry source/copy counts and TRUNCATED only when the fixed
  capacity is deliberately hit.
- The channel is independently seqlocked and publish-on-change.
