# Object selection & use (doors, levers, chests...)

How the 2015 client selects and uses an object (double-click a door), and the
functions the bridge calls to do the same from UE input
(`bridge/src/input_apply.cpp`, `inventory_operation_dispatch.cpp`). Addresses are RVAs
(VA = RVA + 0x400000); every one is prologue-checked and body-decoded against the
Chorizite map. `re/tools/frida/ac_use.py` drives the same chain for RE.

## The legacy flow (a double-click on a door)

```
mouse click in 3D viewport
  -> UIElement_SmartBoxWrapper::MouseDown/MouseUp  (RVA 0x0E6390 / 0x0E64B0)
       m_iidUnderMouse <- Render mouse pick (see below)
       m_SearchReason: sr_Select=2 (single click) / sr_Use=4 (double click)
  -> select:  ACCWeenieObject::SetSelectedObject(iid, reselect)   [cdecl 0x18D110]
  -> use:     ClientUISystem::UseObject(this, iid)                [thiscall 0x165750]
                -> ItemHolder::UseObject(iid, 0, 0)               [cdecl 0x1898B0]
                     -> ClientObjMaintSystem::GetWeenieObject(iid)  [0x1583F0]
                     -> client-side gating (DetermineUseResult 0x189290, ItemUses)
                     -> CM_Inventory::Event_UseEvent(...)         [0x2AD310]
                          -> GameAction 0x0036 (Use) to the server
server does the rest (move-to if needed, door motion, sound), then sends UseDone
  -> CM_Item::DispatchUI_UseDone [0x2A9470]
  -> ClientUISystem::Handle_Item__UseDone [0x1656A0]  (re-enables the next use)
```

Doors need no client-side logic: the client only sends "Use iid"; the server opens
the door and runs any move-to (a distant click works; out-of-range comes back as a
chat error / no-op), and the state change comes back as normal motion/position
updates the bridge already mirrors.

## The two calls the bridge needs

| Function | RVA | Conv | Signature / notes |
|---|---|---|---|
| **`ItemHolder::UseObject`** | `0x1898B0` | **cdecl** | `(uint iid, 0, 0)` -- caller cleans 0xC. **No instance needed.** Calls `GetUISystem` `0x164D30` then `GetWeenieObject` `0x1583F0`. Both `ClientUISystem::UseObject` and `APIManager::IAsheronsCallImpl::UseObject` (`0x15A8A0`) reduce to this. |
| **`ACCWeenieObject::SetSelectedObject`** | `0x18D110` | **cdecl** | `(uint iid, int reselect)` -- caller cleans 8. Writes selected iid -> `0x471E54`, prev -> `0x471E58/0x471E5C`, and sets/clears the weenie's is-selected field (`weenie+0x6C`) for old + new. iid=0 deselects. |

Both are cdecl statics -- no singleton hunt, no `this`. Call on the **main
thread** (queue in the EndScene hook, same as SetMotion -- see
[bridge-hot-path.md](bridge-hot-path.md)).

## The wrapper layer

| Function | RVA | Conv | Notes |
|---|---|---|---|
| `ClientUISystem::GetUISystem` | `0x164D30` | cdecl | literally `mov eax,[0x871354]; ret` (`s_pUISystem` global, deref once) |
| `ClientUISystem::UseObject` | `0x165750` | thiscall | `(uint iid)`; = `ItemHolder::UseObject(iid,0,0)` + `UpdateCursorState` `0x1653D0` |
| `ClientUISystem::ExamineObject` | `0x1657B0` | thiscall | `(uint iid)` -> `CM_Examine::SendNotice_ExamineObject` `0x2B0510` (appraise request); the response arrives in `CM_Examine::SendNotice_SetAppraiseInfo` `0x2B05B0` ([ui-semantic-events.md](ui-semantic-events.md)) |
| `ClientUISystem::Handle_Item__UseDone` | `0x1656A0` | thiscall | server ack; resets the use-in-progress member |
| `APIManager::IAsheronsCallImpl::UseObject` | `0x15A8A0` | stdcall(8) | thin: `ItemHolder::UseObject(iid,0,0)` |
| `APIManager::IAsheronsCallImpl::UseObjectOn` | `0x15A8C0` | stdcall | targeted use (key on door, heal other) |
| `APIManager::IAsheronsCallImpl::SelectItem` | `0x15A7E0` | stdcall(8) | thin: `SetSelectedObject(iid, 0)` |
| `CM_Inventory::Event_UseEvent` | `0x2AD310` | -- | the GameAction sender; do NOT call directly (skips ItemHolder gating) |
| `CM_Inventory::Event_UseWithTargetEvent` | `0x2AD3E0` | -- | ditto, targeted |
| `ItemHolder::DetermineUseResult` | `0x189290` | thiscall | client gating: use vs pick-up vs give (`InventoryRequest` enum: IR_PICK_UP=4 ...) |
| `ItemUses::IsUseable` | `0x0FD860` | thiscall | trivial bit test on the weenie's use flags |

## Selection state globals

| Global | RVA | Notes |
|---|---|---|
| selected object iid | `0x471E54` | written by SetSelectedObject (0 = none); published back as `AcSelection.selected_iid` |
| prev selected iid | `0x471E58` | + `0x471E5C` prev-valid |
| `viewcone_check_object_id` | `0x444BFC` | written by `SmartBox::set_selected_object_id` `0x051BE0` (cdecl) -- feeds the "is my target in view" check, result at `0x444C00` (`SmartBox::is_selected_object_in_view` `0x051BF0`) |

`SmartBox::set_selected_object_id` is a separate view-cone mechanism for the vivid
target indicator, not the real selection.

## Legacy mouse picking (not Mattekar's path)

The client picks during its own render: `Render::GetMouseSelectionObjectID`
`0x14D560` reads a valid-flag `0x46C1A0` + object id `0x46C1B0` filled by the render
pass under the OS cursor (a second slot, flag `0x46C1B8` / id `0x46C1C8`, is the
fallback; the code that writes them has not been located); `Render::pick_ray`
`0x14C220` builds the ray. The result is filled during the draw, which points at a test
against drawn geometry (inferred); the selection sphere plays no part:
`CPhysicsObj::GetSelectionSphere` `0x10F510` has one caller, which sizes the target
indicator (`SmartBox::GetObjectBoundingBox`).

Mattekar picks on the UE side the same way, against each mirrored actor's own geometry
(static-mesh triangles, per-bone part boxes of runtime rigs), with a few-pixel near-miss
fallback; rules in `ue/Plugins/AcBridge/Source/AcBridge/Private/AcWorldPick.h`.
`ac.PickDebug 1` shows what a click would pick and why.

## Door and weenie flags

The spell target check at VA `0x567FD0` reads the selected weenie's stack
at `+0xF8` and pet owner IID at `+0x140`. On the ACCWeenieObject vtable
(`0x7E4F70`), slot `+0x18` reads the item type at `+0xD0` and slot
`+0x10` is `IsPlayer` (descriptor bit `0x08` at `+0x100`). The check
accepts the player predicate or Attackable (`0x10`) and rejects any pet
owner even when either predicate passes.

The client marks doors in `ACCWeenieObject::InqCollisionProfile` (RVA `0x18D910`),
which passes bit 12 of the weenie bitfield at `weenie+0x100` to
`ObjCollisionProfile::SetDoor` (`0x11C4B0`): ObjectDescriptionFlag DOOR (`0x1000`).
The same field carries Openable=0x1 (`SetOpenable` `0x18CAD0`), Stuck=0x4
(`SetStuck` `0x18CB00`), and Attackable=0x10 (`SetAttackable`). The walk reads
`CPhysicsObj+300 -> weenie_obj` and sets `AC_OBJ_IS_DOOR` from the DOOR bit
(`bridge/src/object_walk.cpp`). Examples: a door reads `0x1014`
(DOOR|ATTACKABLE|STUCK), a chest `0x15`, the player `0x1C`.

```
0018d913  mov  eax, [esi+0xa4]    ; weenie CLASS id (doors 412)
0018d91e  mov  [edi+0x10], eax    ;   -> profile id
0018d947  mov  ecx, [esi+0x100]   ; WeenieDesc bitfield
0018d94d  shr  ecx, 4             ; bit 4  = ATTACKABLE (0x10)
0018d950  and  ecx, 1
0018d956  call 0x51c4d0           ; ObjCollisionProfile::SetAttackable
0018d95b  mov  edx, [esi+0x100]
0018d961  shr  edx, 0xc           ; bit 12 = DOOR (0x1000)
0018d964  and  edx, 1
0018d96a  call 0x51c4b0           ; ObjCollisionProfile::SetDoor
```

Beware: `weenie+0xA4` (the value `InqCollisionProfile` stores as the profile id) is
the weenie CLASS id (doors 412 = `0x19C`), NOT the instance iid.

## Bridge channel

### Targeted world sources

Retail evaluates pickup before targeted use. A loose, non-container item returns
2 from `DetermineUseResult`, and `UseObject(iid, 0, 0)` picks it up even when its
useability has target bits. A stuck item (weenie bitfield `0x4`) instead reaches
the useability gate and can set target mode 3 with the world item as its source.
An unowned item with a negative item type returns 7 instead and uses the ordinary
`UsingItem` path.

ACE `Player.HandleActionUseWithTarget` resolves its source only from the player's
inventory/equipment; a world source receives UseDone without an operation. The
bridge therefore clears target mode after a bridge Use only when mode is 3,
the targeting IID is the object just used, and the client says it is unowned.
Owned-item target mode, a different source's target mode, and direct retail input
(including Original View) are left alone. No world-source use-on protocol is added.

`ACCWeenieObject::IsOwnedByPlayer` is RVA `0x18DF90`, thiscall `(weenie) -> int`.
It delegates to `IsOwnedByObject` with SmartBox's player IID, retaining nested-pack
and equipment ownership semantics. Its body ends with `ret` (no stack arguments).
Resolve the weenie with cdecl `GetWeenieObject(iid)` at `0x1583F0`; target state and
the thiscall setter are in [original-view-target-cursor.md](original-view-target-cursor.md).

Live verification: an admin-created Handy Healing Kit (wcid 628) on the ground
returned 2, entered inventory and left target mode at 0. Setting a second world
kit's `PropertyBool.Stuck` to true made it return 1 and arm mode 3 with its own
IID. On the client render thread, the prologue-checked ownership predicate returned
0 for that source and 1 for the carried kit; `SetTargetMode(ui, 0)` cleared 3 -> 0.
After rebuilding the bridge, the same stuck-source Use armed then cleared mode 3.
A carried-kit Use retained mode 3, and a subsequent Use of a missing, different
IID left that carried source's mode unchanged.

### Input transport

`AcInput.use_object_iid` + `use_seq` + `use_verb` (`AcBridge_RequestObjectCommand`).
`use_seq` is a one-shot command counter, not a heartbeat: the bridge edge-detects it
in the per-frame apply (EndScene = main thread, `__try`-guarded) and latches the
attach-time value first so a stale counter never fires. Verbs:

- `AC_USE_VERB_USE` (LMB double-click / F): `SetSelectedObject(iid, 0)` then
  `ItemHolder::UseObject(iid, 0, 0)`. During mouse-look the UE pick falls back to
  the screen center.
- `AC_USE_VERB_SELECT` (single LMB): `SetSelectedObject(iid, 0)` only; iid 0 is
  valid and deselects (click empty world).
- `AC_USE_VERB_EXAMINE` (RMB click without drag): `SetSelectedObject(iid, 0)` then
  `ClientUISystem::ExamineObject(iid)` on the `GetUISystem` singleton. RMB drag stays
  mouse-look; a near-zero-motion release is the click.

A fast double-click can latch select + use in the same UE tick; the subsystem sends
SELECT first so the two seq bumps coalesce bridge-side to the USE (which selects
anyway).
