# Lost-cell recovery for direct position corrections

[Remote position updates](object-update.md#server-corrections-for-remote-objects)
use [destination placement](destination-placement.md) on a newer teleport
stamp, when the object has no resolved cell, or for a distant correction
with packet contact. Both direct branches request sliding placement
(`MoveOrTeleport`, VA `0x516E30`).

## Parking the frame

After `AdjustPosition` (VA `0x512850`), a null destination cell takes the
lost-cell branch of `SetPositionInternal` (VAs `0x5167D8..0x516807`).
It leaves visibility and the old cell, stores the destination frame and
clears the active bit. `store_position` (VA `0x514CA0`) normalizes outdoor
cell ids and origins. The lost-cell key is the resulting full cell id,
including the landblock reached by rebasing an outdoor origin. Indoor
positions whose named cell is missing retain that id and origin. Rotation
is preserved. `GotoLostCell` (VA `0x508CE0`) adds the unparented object to
that cell's bucket. This branch returns the ordinary success code even
though there is no resident placement or new contact yet.
The remote position handler refreshes the distance constraint at the
parked frame after a handled correction (VAs `0x4542ED..0x454317`).

An object with a resolved destination instead runs the placement solver.
An obstruction there returns a placement error and leaves the object out
of the lost-cell registry. A recovered position must still pass clearance
unless the object qualifies for [force placement](force-placement.md).
That classification also applies when a parked frame reenters its cell.

## Replacement, deletion and reentry

The instance, position and teleport stamp tests precede placement.
A newer accepted correction for an object with no cell requests a direct
placement even with packet contact clear. Entering or leaving visibility
removes the object's former lost-cell membership before another frame
can be parked (`prepare_to_enter_world`, VA `0x512A70`,
`prepare_to_leave_visibility`, VA `0x512A10`,
`RemoveFromLostCell`, VA `0x508A80`). `leave_world` (VA `0x5160A0`)
also removes membership before deletion or attachment releases the old
world pose.

Cell initialization detaches the bucket for the initialized id, attempts
reentry for each member and frees that bucket (`InitObjCell`, VA
`0x508D30`). `reenter_visibility` (VA `0x516D50`) reads the stored
frame and calls the same placement solver with flags `0x11`. Bit
`0x10` enables sliding on both entry and recovery. Entering resets
the physics clock and activates a non-static object. A resident clearance
failure consumes the detached entry. A lookup still missing geometry can
park the frame again. There is no second update packet or new stamp on
reentry.

## Core residency seam

The native physics object registry owns the correction manager for each
instance. The placement solver identifies a valid destination whose
geometry is unavailable separately from terminal input and collision
failures. Parking marks the actor unresolved and keeps the normalized
frame available for the next geometry notification. The registry retries
after its collision data provider publishes a residency batch. A still
missing destination remains pending. A blocked resident attempt ends
the retry. Deleting or replacing an instance releases its pending frame.
The existing interpolation snap fallback keeps its own retry state.

The wire-only world feed does not yet own collision residency. The
initialization and destruction of retail cell shadows and the retail
out-of-visibility destruction timer are outside this direct-correction
slice.
