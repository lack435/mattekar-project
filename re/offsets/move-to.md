# Player move-to (MoveToManager)

Issue #3449, protocol v151. A use, a pick-up or a melee approach makes the server send a MoveToObject; the
client's `MoveToManager` turns the player toward the target and runs it there in a straight line (no
pathfinding). The bridge reads the player's `MoveToManager` between frames, cancels a move-to that has stopped
making progress, and publishes the move-to in flight and how the last one ended
(`bridge/src/moveto_watchdog.cpp`). 2015 client, no ASLR; addresses are VAs (RVA = VA - 0x400000). "Live" means
read or called in a running client on 2026-10-23 against ACE with `re/tools/frida/moveto_cancel_probe.js` and
inline probes; "static" means read from the client's code without running it (as in `minigame.md`).

## Why a blocked move-to never stops in retail

`MoveToManager::HandleMoveToPosition` (0x52A990) calls `CheckProgressMade` (0x529D00) every frame. That check
needs 0.25 m/s of progress over the last second; when it fails (and the player is not interpolating or playing
a pending motion) `fail_progress_count` is incremented -- and nothing reads it. The only other give-up is
`movement_params.fail_distance` (distance travelled from the start), and the server's MoveToObject sets it to
`FLT_MAX` (live: 3.4028235e38). So a move-to stopped by a wall, a closed door or a creature runs in place until
the player presses a movement key, which cancels it through `CMotionInterp::DoMotion` -> `cancel_moveto`
(static). ACE abandons its own side of the move-to, so the use never happens either.

Live, a blocked use of the Training Master (0x800056B7) from the Academy greeter room: `movement_type` 6,
`fail_progress_count` climbing ~30 a second (one per frame) to 1168, `previous_distance_time` frozen 40 s back,
the player in RunForward the whole time.

## Reaching the MoveToManager (live)

- Player `CPhysicsObj*`: the global **0x00844D68** (null out of world).
- `CPhysicsObj + 0xC4` (196): `MovementManager*` (`movement_manager`; also in `bridge-hot-path.md`).
- `MovementManager + 0x04`: `MoveToManager*` (`moveto_manager`; +0 is the `CMotionInterp*`).
- Layout check: `MoveToManager + 0x154` (`physics_obj`) == the player.
- `Timer::cur_time`: double at **0x008379A8** (the clock `previous_distance_time` is in).

## MoveToManager fields (live)

| Offset | Field |
|---|---|
| 0x000 | `movement_type` (MovementTypes: 0 Invalid, 6 MoveToObject, 7 MoveToPosition, 8 TurnToObject, 9 TurnToHeading) |
| 0x004 | `sought_position` (Position, 0x48 bytes) |
| 0x04C | `current_target_position` |
| 0x094 | `starting_position` |
| 0x0DC | `movement_params` (MovementParameters, 0x2C bytes; `distance_to_object` +0x08, `fail_distance` +0x18) |
| 0x108 | `previous_heading` (float) |
| 0x10C | `previous_distance` (float; updated only when progress is made) |
| 0x110 | `previous_distance_time` (double; the last time progress was made) |
| 0x118 | `original_distance` (float) |
| 0x120 | `original_distance_time` (double) |
| 0x128 | `fail_progress_count` (reset to 0 on progress) |
| 0x12C | `sought_object_id` |
| 0x130 | `top_level_object_id` |
| 0x13C | `current_command` (0x45000005 WalkForward while walking; the run holdkey promotes it) |
| 0x148 | `initialized` |
| 0x14C | `pending_actions` head: node `{next, prev, type, heading}`, type at +0x08 (7 MoveToPosition while walking, 9 the final TurnToHeading) |
| 0x154 | `physics_obj` |
| 0x158 | `weenie_obj` |

Chorizite's `MovementManager` function addresses in `re/chorizite/movement.md` are wrong for this build (the
known-bad 0x524000-0x52A000 cluster); the entry points below agree with `symbols/entrypoints.tsv` and were
disassembled live.

## The player's own position (live)

`CPhysicsObj.m_position` at +0x48: objcell id at **+0x4C**, the frame origin (landblock-local x y z) at **+0x84**
(the same fields `retail_camera.cpp` and the nameplate capture read). Live, the player stuck in the greeter-room
corner read cell `0x8C0401B1`, (22.66, -30.04) unchanged across both uses. The client's progress check measures
distance to the target, so a chase of a target that keeps pace or moves away fails it too while the player runs;
the bridge's cancel therefore also requires the player to have stayed within 0.5 m for the stall time.

There is no per-walk key: `movement_params.context_id` and `action_stamp` stay 0 for a server MoveToObject, and
`original_distance_time` is set when the forward walk begins (after the opening turn), not when the move-to does
(live, two uses of the same object 1.2 s apart). A second use of the object in flight continues the same record.

## Cancelling (live)

`CPhysicsObj::cancel_moveto` **0x510CC0**, thiscall, no arguments:
`8B 89 C4 00 00 00 85 C9 74 07 6A 36 E8 ...` = `mov ecx,[ecx+0xC4]; test ecx,ecx; je; push 0x36; call
MovementManager::CancelMoveTo (0x524DB0); ret`. A bare `ret`, so a plain `__thiscall` call is safe (no ESP
guard). `MovementManager::CancelMoveTo(0x36)` reaches `MoveToManager::CancelMoveTo`, which stops the motions,
clears the target and resets the manager (`movement_type` 0). Called once on the render thread from an EndScene
listener on the stuck move-to above: `movement_type` 6 -> 0, the player stood (`0x003D0003`) and the client kept
running normally.

## Sticky target initialization (live)

The 2015 `StickyManager` offsets were checked on disk and observed on a live
Misshapen Mite in cell `0x0603002A`. Target ID is a uint32 at `+0x00`,
the owning `CPhysicsObj*` is at `+0x50`, and the initialized flag is a
uint32 at `+0x54`. The target cell is at `+0x0C` and the stored frame's
origin at `+0x44`. The first successful `HandleUpdateTarget` (VA
`0x5563A0`) set initialized while `TargetManager::AddVoyeur` (VA
`0x51B360`) was still on the call stack. The following
`StickyManager::adjust_offset` (VA `0x556050`) observed the set flag.
