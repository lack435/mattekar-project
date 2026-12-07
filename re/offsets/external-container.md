# External container session and graph

2015 retail client; used by `bridge/src/external_container_capture.cpp` and
`inventory_operation.cpp`. Probe: `re/tools/frida/external_container_probe.js`.

## Authoritative completed-open session

The completed open is owned by the retail external-container UI callback, not by
`ClientUISystem` fields or `CPlayerSystem::mOpenContainerID`.

| Fact | RVA / offset | Notes |
|---|---:|---|
| `ClientUISystem*` global | `0x471354` | |
| `ClientUISystem.groundObject` | `+0x18` | approach/use intent; set before the player reaches the object |
| `ClientUISystem.requestedGroundObject` | `+0x1c` | diagnostic requested IID; may survive an interrupted approach |
| `gmExternalContainerUI::SetGroundObject` | `0x0cc7c0` | nested setter on the actual external UI instance; validate `+0x610` after return |
| `gmExternalContainerUI::RecvNotice_SetGroundObject` | `0x0ccbc0` | server-notice entrypoint on a different receiver object; supplies authority context |
| `gmExternalContainerUI.groundObjectID` | `+0x610` | exact IID after `SetGroundObject` |
| `gmExternalContainerUI::CloseCurrentContainer` | `0x0cc8a0` | receiver is the external UI instance captured by the nested callback |

- `CPlayerSystem::mOpenContainerID` (`+0x2c8`) stays the player IID while a ground
  corpse is open: it is contained-backpack navigation state, not the
  external-container session.
- Both `ClientUISystem` fields can change before the retail surface opens and can
  stay nonzero after an interrupted approach; they are diagnostic pending state
  only.
- Publish an active session only inside the nested callback order:
  `RecvNotice_SetGroundObject(iid)` enters on the main thread, its original calls
  `SetGroundObject(iid)` on the external UI instance, and that setter returns with
  `+0x610` equal to the same IID. The two callbacks use different `this` objects,
  so reading `+0x610` from the notice receiver is invalid.
- Clear the hook-owned IID on close, range exit, server stop-viewing, bridge
  reload, or player-epoch change.
- Mattekar's loot-panel close goes through the serialized inventory mailbox to
  `CloseCurrentContainer`, accepted only for the current external root and epoch;
  the ordinary close callback then clears the published session, keeping the
  Mattekar panel and retail container state synchronized.

### Who closes it (#2342)

Proved live with `re/tools/frida/external_close_probe.js` (listeners with
backtraces on the close and its callers; 2 Oct 2026, ACE).

| Fact | RVA | Notes |
|---|---:|---|
| `ClientUISystem::SetGroundObject(iid, bool)` | `0x1652b0` | iid 0 raises the `SetGroundObject(0)` notice through `CM_Item::SendNotice_SetGroundObject` (`0x2a9750`) |
| Game event `0x0052` CloseGroundContainer case | `0x15be57` | in the net-blob event switch (table `0x55d77c`, index bytes `0x55d7d4`); `ClientUISystem::SetGroundObject(0, 0)` when the iid is the open ground object |
| `gmExternalContainerUI::OnVisibilityChanged` | `0x0ccb40` | calls `CloseCurrentContainer` on a hide |

- The server's close: event `0x0052` -> `ClientUISystem::SetGroundObject(0)` ->
  notice -> `gmExternalContainerUI::SetGroundObject(0)` (clears `+0x610`, hides
  the window) -> `OnVisibilityChanged(false)` -> `CloseCurrentContainer`, which
  finds `+0x610` already 0 and does nothing. `RecvNotice_StopViewingObject` is not
  on this path.
- ACE sends `0x0052` from `Container.FinishClose`: the player's close (the Use the
  close sends), opening another container, logout, and the chest reset timer
  (`Chest.Open` schedules `Reset` after `ChestResetInterval`, default 120 s).
  The reset is what closed the chest "after a refused merge": a refused merge
  (`InventoryServerSaveFailed`, "Target not valid!" / "The Arrows can't be
  merged") calls nothing on the container, and an open chest with no merge closes
  at the same 120 s.
- The player's close (the window's close button) reaches `CloseCurrentContainer`
  with `+0x610` still set; it sends the Use, and the server's `0x0052` follows.
  The bridge labels a `CloseCurrentContainer` call as the player's only in that
  case (`external_container_close_policy.h`); a session closed with no evidence
  reads as the server's.

## Preferred and exact Take

| Action | Native path | RVA | Required behavior |
|---|---|---:|---|
| Preferred Take | `CPlayerSystem::PlaceInBackpack` | `0x15e5e0` | Pass `false` so the client honors its preferred destination and automatic stack merge, with the split globals holding the whole stack (below). |
| Exact Take | `ACCWeenieObject::UIAttemptPutInContainer` | `0x18e4b0` | Pass the owned destination IID and the correct item-slot or child-container ordinal. |

The placement reads how much to move from the toolbar's split globals (quantity `0x41D7EC`,
its stack `0x41D7F0`), which retail sets to a stack's count when the player selects it
(`gmToolbarUI::HandleSelectionChanged`, RVA `0x0c0010`, VA `0x4c0010`). `ItemHolder::AttemptAutoMerge` (`0x188a70`) merges
only into a same-kind stack with room for that whole quantity; otherwise the item goes to a free slot.
A bridge Take does not select its source, so the globals held the last selection (1 with nothing
selected) and a full stack merged into any partial stack, as much as fitted (#2322; live, ACE: 1,000
Arrows against a 10-Arrow stack left 10 in the chest). The bridge writes the source's whole count into
both globals for the call and restores them after; the same 1,000 then lands whole in a free slot. A
take the server refuses for burden ("You are too encumbered to carry that!") leaves the stack in the
chest and the session open.

The source must belong to the current validated external session. Exact
destinations must belong to the complete owned inventory graph; ordinary items and
child containers use separate ordinal namespaces. A successful Take requires both
coherent generations to advance: the source disappears from the same external
session and the owned inventory proves the IID/stack delta or exact placement.
Either snapshot may arrive first; the terminal result is immutable and published
only after the paired postcondition holds. A full pack rejects the first Take and
the external snapshot retains every unlooted item.

## Container graph

The opened root is an ordinary `ACCWeenieObject`, with the same fields as the
player-inventory graph ([inventory-wield.md](inventory-wield.md)):

- object inventory pointer at `+0x50`;
- item and child-container capacities at `+0xc8` and `+0xcc`;
- ordered item list at object inventory `+0x10`, count at `+0x1c`;
- ordered child-container list at object inventory `+0x28`, count at `+0x34`.

The server can publish the root weenie before its contents: the root inventory
pointer is null before the authoritative open notice and valid after
`SetGroundObject` returns. Keep the last coherent snapshot during that transition
rather than publishing an apparently complete empty container.

## Transport

The external snapshot has its own header (root name, layered icon, session
generation, close reason), not the player inventory's 128-byte header. The item
array is bounded at 4,096 content nodes; the root descriptor lives in the header
and does not consume a content slot.
