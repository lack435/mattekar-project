# Stage 3 physics shadow comparison

Set `ac.PhysicsShadow 1` before entering the world in a retail PIE session.
Start with a fresh bridge so the raw ring retains the login and object creation
traffic. The message shadow domain owns the comparison because it already
matches the raw ring to the current retail writer. The physics predictor keeps
its own reader cursor. The retail world, object and activation events drive
the predictor in callback order. Publication samples compare the resulting
states.

The simulator uses the installed physics and motion DAT records, inbound state,
and executed modern movement inputs. The player runs the native player
predictor. Remote objects run the same per-object clock, transition routines,
motion sequences, and remote position manager, with geometry resident around
the predicted player. The sample poses serve only as observations for the
comparison.

For a newly created remote object with no parent and a nonzero cell,
`SmartBox::HandleCreateObject` (VA `0x454D20`) calls the position-taking
`CPhysicsObj::enter_world` overload (VA `0x516E10`). It stores the supplied
frame and calls the common entry routine (VA `0x516C70`) with the placement
option set. The common entry takes the retail timer as its update clock and
submits placement flags `0x11`. A successful placement activates the object
unless physics state bit 0 is set, discards link animations, and notifies its
movement manager. Failed placement does not activate the object. The shadow
uses the message's captured clock for this initial activation and needs
resident geometry before it can resolve placement. A server correction whose
destination is unavailable waits for the native position manager to retry the
same placement when that cell becomes resident.

## Population and tolerances

Compare the resolved, unparented local player and nearby resolved, unparented
objects within 96 metres of the retail player. Player identity and the public
player flag identify both local and remote players. Missile physics identifies
missiles. Among the remaining creature rows, attackable rows count as creatures
and the rest count as NPCs. The static bucket contains all other objects.

Each eligible object contributes one observation per frame. An observation
with no native pose counts as unavailable. Compute the divergence rate over
observations with a native pose and report the unavailable count alongside it.
The exact-cell test is independent of the position comparison, whose origins
are rebased to one landblock. Live comparison has no common substep count, so
the position tolerance from the sphere-sweep policy uses its 0.1 mm floor.
Contact plane components use 0.0001. Cell, contact presence and identity,
water contact, walkability, motion commands, animation identity, and the
authored animation frame selected by flooring the cursor compare exactly.

## Local evidence

The session writes an APSC capture under `Saved/NativePhysicsShadow`. The log
records the first divergence in each object-class and difference-mask group
with its bridge frame, object id, raw message watermark and both positions.
The minute summary and session close report cumulative class counts. Set
`Log LogAcPhysicsShadow Verbose` for counts by mask.

The mask uses these bits.

| Bit | Difference |
|---|---|
| 0 | Cell |
| 1 | Position |
| 2 | Contact presence or water contact |
| 3 | Contact cell |
| 4 | Contact plane |
| 5 | Walkability |
| 6 | Interpreted motion commands |
| 7 | Animation identity or cyclic state |
| 8 | Authored animation frame |

The reader stops comparison when a ring sequence or frame batch is incomplete.
The capture trailer records raw late attach, laps, epoch changes, producer
drops, and frame gaps separately. Invalid capture data without a measured loss
leaves an incomplete file. A raw watermark marks message admission, as described in
[retail physics observations](physics-shadow-observations.md). Unsupported
local input calls are counted in the summary. Keep recordings on the local
test machines.
