# Cursor state and final-application boundary

ADR 0023: the client-owned cursor enum, busy lifecycle, and the boundary that
commits every native cursor family (`bridge/src/legacy_input.cpp`). RVAs off the
fixed base `0x400000` in the 2015 client.

## Supported cursor enum

`DBObj::GetDIDByEnum(result, value, 6)` for values 0 through 64 returns this
nonzero map (`re/tools/frida/cursor_state_p0_probe.js`); unlisted values return
zero.

| Enum | DID | Enum | DID | Enum | DID |
|---:|---:|---:|---:|---:|---:|
| 1 | `0x06004D68` | 15 | `0x06004D75` | 29 | `0x06004D81` |
| 2 | `0x06004D69` | 16 | `0x06004D76` | 30 | `0x06004D82` |
| 3 | `0x06004D6A` | 17 | `0x06004D77` | 31 | `0x06004D83` |
| 4 | `0x06004D6B` | 18 | `0x06004D78` | 32 | `0x06004D84` |
| 5 | `0x06004D6C` | 19 | `0x06004D79` | 33 | `0x06004D85` |
| 6 | `0x06004D6D` | 20 | `0x06004D7A` | 34 | `0x06004D86` |
| 7 | `0x06004D6E` | 21 | `0x06004D7B` | 35 | `0x06004D87` |
| 8 | `0x06004D6F` | 22 | `0x06004D7C` | 36 | `0x06004D88` |
| 9 | `0x06004D70` | 23 | `0x06004D7D` | 37 | `0x06004D89` |
| 10 | `0x06004D71` | 24 | `0x06004D7E` | 38 | `0x06004D8A` |
| 11 | `0x06004D71` | 25 | `0x06004D7F` | 39 | `0x06004D73` |
| 12 | `0x06004D72` | 26 | `0x06004D7F` | 40 | `0x06005E6B` |
| 13 | `0x06004D72` | 27 | `0x06004D80` | 41 | `0x06005E6A` |
| 14 | `0x06004D74` | 28 | `0x06004D81` | | |

The duplicate pairs 10/11, 12/13, 25/26, and 28/29 are distinct enum states
that share authored artwork. The catalog must preserve both enum identities even
when their source DID is the same.

The cursor selector (`ClientUISystem::UpdateCursorState`) chooses these global
families:

- default without/with a found object: enum 1/2;
- melee or missile without/with a found object: enum 3/4;
- magic without/with a found object: enum 5/6;
- busy without/with a found object: enum 14/15 (the hourglass);
- use-target with no target: enum 39;
- use-target compatible/incompatible: enum 40/41.

Client-authored drag and resize DIDs `0x06006119`, `0x06006126`, `0x06006127`,
`0x06006128`, and `0x06005E66` are direct UI-element assignments: they are applied
without an `UpdateCursorState` call and are not selected by its global-state
branches.

## Item drag

With an item on the cursor, retail shows its state cursor with a found object, the action
variant of the current mode (enum 2 `0x06004D69` in default mode). It applies no drag
cursor. `UIElementManager_StartDragandDrop` hands mouse capture to the drag element, which
has no cursor of its own, so `UIElementManager_CheckCursor` falls back to the manager's
default (the `UpdateCursorState` family). While the drag element holds capture,
`SwitchMouseOver` enters no other element, so hover cannot change the found object; it stays
the item that was pressed. `0x06006119` is a UI element's own move cursor, not an item-drag
cursor.

Verified live on 2026-09-29 (#1953). Mouse messages were posted to the client's render window
(`Turbine Device Class`) to drag a robe out of the retail backpack, over the pack, the vendor
window and the world, and release it on its own slot. The final cursor channel read
`0x06004D69` throughout. `SetCursor` re-applied it about 360 times in roughly 2 s, and never
with another DID. The dragged icon is drawn centred on the pointer. The world pick does not
follow posted messages, so this run could not show whether a world pick mid-drag changes the
found object.

Mattekar: item drags lease `AC_CURSOR_ROLE_ACTION` above every hover role for the whole drag
(`UAcCursorLeasedDragOperation`).

## Busy authority

The busy counter `m_cBusy` and the server `UseDone` completion are the busy
authority. A cast (accepted or refused) opens `m_cBusy` 0 -> 1 and immediately
selects enum 14 (`0x06004D74`). The server `UseDone` path returns the counter to 0
and calls `UpdateCursorState` on the same client thread, restoring the mode cursor
(e.g. magic `0x06004D6C`, or default `0x06004D68` after a refusal) without pointer
movement. The interval lasts about 1.4 s for an accepted spell and ~12 ms for a
refused one. Frida suppresses nested hook callbacks inside a WndProc hook, so a
probe that drives the cast from there sees the open edge only as a manager-field
change.

## Final-application boundary

**`UIElementManager::SetCursor` (RVA `0x0005A910`,
`thiscall(this, did, hotX, hotY, bool)`) is the final-application seam.**
`UpdateCursorState` is only a selector for global world/target/busy state, not the
universal boundary: UI-element assignments (e.g. a resize cursor with hotspot
`(16, 16)`) go through `SetCursor` outside any `UpdateCursorState` call. Do not
build a cursor channel on `UpdateCursorState` alone. Direct UI assignments and the
global path converge at the `SetCursor` completion hook.

Input-fence rules the bridge follows:

- Promote the pending input fence wrap-aware at the correlated `SetCursor`
  completion; do not stamp observations with the last dispatched sequence (that is
  temporal attribution, not causation).
- Expire unmatched mouse points after 250 ms; consume a matched point only after
  correlated `SetCursor` completion; clear the proven fence and recent points on
  queue overflow.
- Bind a cursor record to the current bridge epoch; never accept a retained record
  from before a bridge reload.
- A stationary pointer changes no DID and fires no `SetCursor`; the last committed
  DID stays valid.

The cursor channel publishes the final DID, semantic context,
visibility/classification flags, application epoch, committed epoch, and exact
input fence through its own seqlock channel.

## Object-pick completion and hover identity

- `SmartBox::find_object` is cdecl at RVA `0x00051CA0`; `SmartBox::set_found_object`
  is cdecl at RVA `0x00051D30` and completes UI-item and explicit-miss paths
  (`object_id == 0`).
- The completed found-object IID is the SmartBox global at RVA `0x0043DA44`
  (Chorizite name `click_object_id`). It is current picker state, not the selection
  channel; a cert run must observe it clear at an off-target control before
  accepting a later nonzero hover sample.
- The render-selection pending byte is at RVA `0x0043DA48`: `find_object` sets it,
  and render completion clears it before publishing the found-object notice. A zero
  byte does not prove the UI has applied its final cursor (releasing the coalescer
  on it reintroduced item-to-item fallback flicker), so it is not a publication
  boundary. Neither is an elapsed-time deadline or the end of the input batch:
  valid cursor applications cross those boundaries.
- The UI manager's runtime `DynamicCast` virtual is at vtable byte offset `0x94`.
  Hover classification returns type `0x10000032` for object-bearing UI items and
  `0x10000030` for the world SmartBox wrapper.
- `SwitchMouseOver` emits a transient null target before the resolved element
  during mouse motion. The bridge ignores that null half and coalesces exact
  element pointers into semantic item, world, and ordinary-UI hit classes.
  Item-to-item and world-to-world movement retains the active pick; crossing
  between classes releases only the prior class.
