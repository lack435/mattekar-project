# Bridge hot path -- offsets the read loop needs

Field offsets come from `acclient.pdb` via `cvdump -t` ([struct-layouts.md](struct-layouts.md)).
The PDB is from the 2013 build and the target exe is 2015: intra-object layouts are
build-stable, but addresses are not, so singleton addresses live in
[globals.md](globals.md). Every offset here is confirmed against the running 2015
client and used by `bridge/src/object_walk.cpp` / `object_table.h`.

## Walking the world object table

`CObjectMaint` (the singleton) holds the live objects in intrusive hashes:

```
CObjectMaint + 132  -> object_table          : LongHash<CPhysicsObj>
CObjectMaint + 180  -> weenie_object_table   : LongHash<CWeenieObject>
CObjectMaint + 460  -> object_inventory_table : LongHash<CObjectInventory>
```

`LongHash<T>` derives `HashBase<unsigned long>` (size 24):

```
+4   table_mask   (uint32)
+12  buckets      (T** -- array of chain heads)
+16  table_size   (uint32, number of buckets)
```

Each chain node derives `HashBaseData<unsigned long>` (size 12) at object offset 0:

```
+0   __vfptr      (vtable ptr -- HashBaseData is polymorphic)
+4   hash_next    (next node in chain, or null)
+8   id           (uint32 -- the AC object id / hash key)
```

> Both `HashBaseData` and `HashBase` have a **vptr at offset 0**; the offsets above
> already account for it -- do not add another 4 when re-deriving by hand.

Because the hash is intrusive and `LongHashData` is `CPhysicsObj`'s first base, a
node pointer **is** a `CPhysicsObj*`:

```
buckets    = *(void**)(objmaint + 132 + 12)
table_size = *(uint32*)(objmaint + 132 + 16)
for (i = 0; i < table_size; ++i)
    for (node = buckets[i]; node; node = *(void**)(node + 4))   // hash_next
        objId        = *(uint32*)(node + 8)                     // == phys+8
        CPhysicsObj* phys = (CPhysicsObj*)node
```

## Per-object fields (offsets within `CPhysicsObj`, size 376)

| field | offset | notes |
|---|---:|---|
| object id | **+8** | from the `HashBaseData.id` base |
| `part_array` | +16 | `CPartArray*` -> `setup_id` via the chain below |
| `parent` / `children` | +64 / +68 | attached parent / child objects ([struct-layouts.md](struct-layouts.md)) |
| `m_position` (`Position`) | **+72** | see breakdown below |
| `cell` (`CObjCell*`) | +144 | current cell pointer |
| `state` / `transient_state` | +168 / +172 | physics state flags |
| `movement_manager` | +196 | `MovementManager*` (null for static objects) |
| `m_velocityVector` | +224 | vertical physics only; ~0 while walking ([camera.md](camera.md)) |
| `m_scale` | **+276** | render scale |
| `weenie_obj` | +300 | `ACCWeenieObject*` (game-logic view) |

`Position` (at `CPhysicsObj+72`, size 72) = `PackObj`@0, `objcell_id`@4, `frame`@8.
`Frame` (size 64) = quaternion `qw,qx,qy,qz`@0..12, 3x3 matrix `m_fl2gv`@16, origin
`m_fOrigin`@52. So absolute within `CPhysicsObj`:

```
cell id     : +76        (uint32)      // 72 + 4
quaternion  : +80 .. +92 (4x float w,x,y,z)
origin x/y/z: +132/+136/+140 (float)   // 72 + 8(frame) + 52(origin)
```

This maps onto `AcObject` in `shared/include/ac_bridge_protocol.h`.

### Model id (`setup_id`)

```
CPhysicsObj + 16  -> part_array (CPartArray*)
CPartArray  + 84  -> setup      (CSetup*)
CSetup(DBObj)+ 40 -> m_DID      (uint32 == setup_id, 0x0200xxxx)
```

`CSetup` derives `SerializeUsingPackDBObj` -> `DBObj` at offset 0; `DBObj.m_DID` is
at +40. The humanoid player resolves to `0x0200004E`.

### Placement frame id (`placement_id`)

The object's current placement frame (Placement enum: 0=Default, 1/2=RightHand
wield, 3=LeftHand, 101=Resting, 102+=hooks); the client poses a setup's parts with
this frame, so the UE mirror picks the matching per-placement mesh variant.
`CPhysicsObj::SetPlacementFrame[Internal]` (RVA `0x111E50`/`0x110160`) delegate to
`CPartArray::SetPlacementFrame` (`0x119F00`), which calls
`CSequence::SetPlacementFrame` (`0x1255B0`); that stores the `AnimFrame*` at
`CSequence+0x3C` and the **id at `CSequence+0x40`**. `CSequence` is inline at
`CPartArray+0x8`:

```
CPhysicsObj + 16   -> part_array (CPartArray*)
CPartArray  + 0x48 -> sequence.placement_frame_id (uint32)
```

### Motion state (`anim_state`)

The bridge publishes each object's current motion as a **MotionTable cycle key**
(`stance << 16 | command & 0xFFFFF`). The Chorizite `MovementManager` getter
addresses (`InqInterpretedMotionState` etc., VA `0x524230`) are mid-instruction in
the 2015 build (the known-bad `0x524000-0x52A000` cluster), so read the embedded
state directly (`re/tools/frida/ac_motion_probe.py`):

```
CPhysicsObj + 196  -> movement_manager (MovementManager*)
MovementManager + 0 -> motion_interpreter (CMotionInterp*)   // no vptr; field 0
CMotionInterp + 8   -> physics_obj  (== this CPhysicsObj -- validate before trusting)
CMotionInterp + 72  -> interpreted_state.current_style    (MotionStance, e.g. 0x8000003D NonCombat)
CMotionInterp + 76  -> interpreted_state.forward_command  (MotionCommand: Ready/WalkForward/RunForward)
CMotionInterp + 80  -> interpreted_state.forward_speed    (published as anim_speed; signed)
CMotionInterp + 84  -> interpreted_state.sidestep_command (SideStepRight 0x6500000F while active, 0 at rest)
CMotionInterp + 88  -> interpreted_state.sidestep_speed   (signed; negative = left)
CMotionInterp + 92  -> interpreted_state.turn_command     (TurnRight 0x6500000D while active, 0 at rest)
CMotionInterp + 96  -> interpreted_state.turn_speed       (signed; negative = left)
anim_state = (current_style << 16) | (forward_command & 0xFFFFF)
```

- Read the **INTERPRETED** state, not the raw state (current_style@+28,
  forward_command@+32): raw `forward_command` is `WalkForward` for both walking and
  running (run = WalkForward + higher speed). Interpreted keys: standing
  `0x003D0003` (Ready), walking `0x003D0005` (WalkForward), running `0x003D0007`
  (RunForward). Backward = WalkForward + negative speed.
- Left turn/strafe normalize to the RIGHT command with a negative speed
  (`MotionInterp::adjust_motion`).
- **The SPEED floats are persistent magnitudes, not activity signals:** they idle at
  1.0 and keep their last value after release. The COMMAND word is the on/off gate,
  so publish each speed gated on its command (`side_speed = sidestep_command ? raw :
  0`). Run play-rate scaling by the Run skill is unverified.

## Authoritative animation cursor

`CPartArray` embeds its `CSequence` at `+8`; the currently rendered node and frame
(`re/tools/frida/sequence_probe.js`):

```
CSequence + 0x0C  first_cyclic_anim (AnimSequenceNode*)
CSequence + 0x30  frame_number      (double)
CSequence + 0x38  curr_anim         (AnimSequenceNode*)

AnimSequenceNode + 0x04  DLListData entry / next (DLListData*)
AnimSequenceNode + 0x08  previous   (DLListData*)
AnimSequenceNode + 0x0C  animation  (CAnimation*)
AnimSequenceNode + 0x10  framerate  (float)
AnimSequenceNode + 0x14  low_frame  (int32)
AnimSequenceNode + 0x18  high_frame (int32)

CAnimation + 0x28  m_DID
CAnimation + 0x48  num_frames
```

Accept the cursor only when the DID is an Animation (`0x03`), frame/rate are
finite, and the authored range lies within `num_frames`. Publish the node identity
as a per-object monotonic generation counter (the process-local pointer never
crosses shared memory). An invalid observation clears `AC_PLAYBACK_VALID` and the
UE reader uses its semantic fallback.

In the installed 2015 client, `AnimSequenceNode::GetNext` (RVA `0x1269E0`) and
`GetPrev` (`0x1269F0`) load an embedded list-entry pointer, return zero unchanged,
and subtract 4 from a nonzero link to recover its enclosing animation node. The
list ends at a null link. Playback loops by returning to `first_cyclic` after
reaching that end. Link removal updates the adjacent entries and unlinks the
removed node before destroying it. Each motion trace sample resolves live links
on return from `Client::UseTime`. Verified by a hidden-stock Rithwic run-stop
with queued run and idle clips.

## Local player

```
CPlayerSystem + 488  -> playerID   (uint32, the local player's object id)
CPlayerSystem +  48  -> playerModule (CPlayerModule, embedded; the PlayerModule base
                        the option getters take is CPlayerSystem + 0x34)
```

> (!) **The `0x50000000-0x5FFFFFFF` GUID range is EVERY player, not just the local
> one.** In a populated area `CObjectMaint` holds several 0x5 ids; picking "the one in
> the 0x5 range" flips to strangers frame to frame and silently corrupts anything
> keyed to the player. Always resolve the local id from `CPlayerSystem+488`.
> `object_walk.cpp::ReadLocalPlayerId()` does this (it accepts `0x47119c` as either
> the instance base or a pointer to it and validates the id).

## `CameraManager` (size 192)

```
+16  pivot_object_id     +36  target_object_id
+24  pivot_offset (Vec3) +44  target_offset (Vec3)   +72  viewer_offset (Vec3)
+56  direction (Vec3)    +88  m_rCameraStiffness     +184 m_bEnabled
```

`CameraManager` stores targeting/offsets, not a final view; the instance is
`SmartBox.camera_manager` (+160). The bridge reads the composed camera from
`SmartBox.viewer` ([camera.md](camera.md), [client-functions.md](client-functions.md)).

## Walk validation

A shifted base address or offset makes every per-object read garbage with no
inherent error, so the walk validates before trusting: the table shape is sane
(`table_mask == table_size - 1`, readable buckets), the local player id round-trips
through `object_table` to a `CPhysicsObj` with a finite origin, and every published
origin/quaternion is finite. On failure it fails closed rather than publishing.

## Input write-back

The bridge drives the character by calling the client's own input/movement
functions from the EndScene hook (UE Enhanced Input -> `AcInput` -> bridge;
[`bridge/src/input_apply.cpp`](../../bridge/src/input_apply.cpp)). Addresses and
prototypes are in [client-functions.md](client-functions.md).

- **Locomotion** -- `ACCmdInterp::SetMotion(motion, fOn)` (RVA `0x18C140`): forward,
  walk-backward, turn L/R, strafe L/R, edge-reconciled (a call only when the desired
  motion set changes). Keymap-independent and works while AC is backgrounded.
  **Run/walk is not a separate motion id:** forward is always raw `WalkForward`, and
  the run HOLDKEY promotes it to `RunForward`. Drive the holdkey with the client's own
  `CMotionInterp::set_hold_run` (VA `0x529780`), which re-applies the current
  movement in place; it no-ops unless the state flips, so call it every input frame.
  A raw holdkey poke desyncs the promotion and leaves run unable to stop.
- **Mouse-look** -- `CPhysicsObj::set_heading(deg, send_event=1)` (RVA `0x114C60`):
  right-mouse spins the character heading 1:1 and networks it; UE owns the camera in
  this mode. Sent only when the heading moves.
- **Jump** -- `ClientCombatSystem` autonomous path: `CommenceJump` arms/charges on
  press, `DoJump(autonomous=1)` fires on release (RVAs `0x16B210`/`0x16BCD0`/
  `0x16BE50`). The non-autonomous path (GameAction `0xF7C9`) is unhandled by the
  emulator.
- Use, select, examine, attack, cast, and sit: see
  [object-selection-use.md](object-selection-use.md), [combat-bar.md](combat-bar.md),
  [magic-cast.md](magic-cast.md), [later-actions.md](later-actions.md).
- Deferred: analog turn (`AcInput.turn_rate` is reserved and unused; turning uses
  the discrete TURN_* motions).

Safety: every game call is under `__try/__except` with POD-only locals and runs on
the render thread only. The `ACCmdInterp` instance is found by scanning rw memory for
its vtable (`0x7E4BD0`, validated by `+8 == *player_object`), cached per login, and
rescanned on relogin. UE must heartbeat `AcInput.seq` within 500 ms and set
`AC_INPUT_ENABLED`, else the bridge releases all motion (and completes any armed
jump), so losing the UE side cannot leave the character stuck moving.
