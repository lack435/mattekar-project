# Destination placement for object corrections

## Entry and ownership

The [remote correction](object-update.md#server-corrections-for-remote-objects)
selects a placement on a newer teleport stamp or when the object has no
resolved cell. An ordinary accepted update with PositionPack contact clear
consumes the stamp and leaves the position alone. With contact set it queues
interpolation below 96 m and otherwise places immediately
(`MoveOrTeleport`, VA `0x516E30`). Interpolation can also fall back to
placement (`InterpolationManager::UseTime`, VA `0x556B40`).

These placements use the sliding-enabled `SetPositionSimple` rule
(VA `0x516DB0`, flags `0x1012`). The packet bit carries no contact plane
and does not enable or disable the support probe. A fresh transition owns
the candidates and contact. Its path is initialized with the destination
cell and frame and a null starting position (`0x512960`, `0x50D8F0`).
It takes no sweep steps from the object's previous cell and reads no old
contact. For comparison, the other `SetPositionSimple` option
(flags `0x1002`) disables the search rings and rejects a different checked
cell or a positive X or Y change of at least 0.05 m.

`SetPosition` (VA `0x516BC0`) uses the first two Setup spheres at most,
scaled with the body and oriented by the received frame for collision.
With no Setup sphere it uses one unscaled sphere with local centre
(0, 0, 0.1) and radius 0.1 m (initializer VA `0x6FD280`). With no part
array its step-down height is zero. Physics-state bit `0x40` suppresses
the placement step-down and allows placement over wholly wet terrain.

## Resolve the supplied destination

`AdjustPosition` (VA `0x512850`) accepts local cell numbers 1 through 64,
0x100 through 0xFFFD and 0xFFFF. The last number is a lookup key in the
interior branch and typically has no visible cell.

- For an outdoor destination, use position origin, with each horizontal
  component replaced by zero when its magnitude is strictly below
  0.0002 m. The local cell coordinates are floor(X / 24), floor(Y / 24).
  Add eight times the encoded landblock coordinates, require each result
  in [0, 2040), and rebuild the landcell id. Rebase the origin modulo the
  192 m block width. The resulting cell must be resident. See
  `LandDefs::adjust_to_outside` (VA `0x5AAC70`).
- For an indoor destination, resolve the named EnvCell first. Transform
  the first local sphere centre by the destination frame and test that
  point in the named cell's membership BSP. When it is outside, test the
  cell's resident visible children in the EnvCell record's order
  (`find_visible_child_cell`, VA `0x52E8B0`). The first containing child
  wins. If none contains it, the named cell's seen-outside flag permits
  the outdoor origin lookup above. The rotation stays the received
  rotation throughout. An unresolved destination produces no placed
  result. Retail's object registry can park such a frame in its lost-cell
  list (`0x5166D0`). The core's placement seam reports failure and
  leaves the pending interpolation snap available for retry.

## Validate and find support

`find_placement_position` (VA `0x50CC40`) runs the following sequence.

1. Initial placement validates the destination and its overlapping cells.
   Terrain can lift the origin to remove penetration. EnvCell physics
   BSPs can push both spheres away from a face by the same offset
   (`0x53A6C0`, `0x539A20`). A leaf checks its polygons in order and can
   report solid without a face. A straddling traversal checks the
   centre-side child first. If a face is now present, stop and report
   the shared solidity bit as the result. Otherwise inspect the
   opposite child with solidity disabled and use its result
   (`0x53DAB0`, `0x53E4E0`). The second sphere inherits the first
   sphere's face and solidity during that trial. A reported hit with
   a face pushes the tested sphere to the selected side of the plane.
   With solidity active, invert the desired signed distance for a
   solid hit and invert it again on the zero-or-negative side. With no
   face, double the next face's push radius. Restart with the primary
   radius after a push. Twenty obstructed trials fail the BSP pass.
   Shadow-object collision is skipped during this initial pass
   (`0x52CD40`, `CObjCell::find_obj_collisions`). The current candidate
   is tested first with up to three retries, then other overlapping
   candidates. An adjusted or slid result can get one extra round of
   current/other checks before validation gives up (`0x50BCE0`).
2. Normal placement (`0x50C520`) clears contact and sliding state and
   runs clearance at the validated frame. BSPs and object shapes test
   overlap. Terrain still applies its vertical gap rule and can establish
   contact. On failure and with sliding enabled, search concentric rings
   around that frame. For radius below 0.125 m search up to 2 m with the
   given radius. Otherwise search up to 4 m using at least a 0.48 m
   radius. Use ceil(search distance / effective radius) rings when the
   quotient is at least one. Each ring has twice the ceiling of its
   accumulated angular sample count, increasing by
   (ring spacing / effective radius) * 3.1416f per ring. Start at +Y
   and rotate toward +X. Each candidate gets a fresh
   clearance attempt. A valid candidate commits its selected cell and
   frame. Exhaustion fails placement.
3. If step-down is enabled, probe locally with the placement slope
   allowance 0.0871557f. With one sphere and a requested drop bigger than
   its diameter, use half the radius. If the remaining drop still
   exceeds the diameter, try half that drop first and, if it fails, try
   the same half distance again from the resulting check state
   (`0x50CD5B..0x50CD96`). The probe reuses transition support tests and
   finishes with normal placement clearance (`0x50BD70`). On failure,
   restore the valid placement from before the probe and clear contact.
   With step-down disabled, keep the clearance pass's contact.
4. Commit the selected cell and resolved block-local origin. The object's
   contact is the resulting valid plane, with that plane's own cell id
   and water bit. The object is walkable when it has contact and the
   normal Z is at least 0.66417414f (`SetPositionInternal`,
   VA `0x515E30`). The probe's lower slope cut allows a
   placement to have contact without walkability.

The placement path uses the same resident landblocks, EnvCells and
obstacle definitions as [sphere movement](sphere-transition.md).
Retail hooks, storage objects and corpses use a separate object-class
bypass after cell lookup (`0x5166D0`, `ForceIntoCell` at `0x516160`).
That branch sets the received frame and changes cells without the sphere
validation and support pass described here.

Compare
placement acceptance and, on acceptance, final cell, contact presence and
cell, and walkability exactly. Compare the block-local origin with the
0.1 mm floor of the stage 3 policy since there are no movement substeps.
Use the existing plane comparison. The local runner can initialize the
destination and call the retail placement routines directly against the
same installed geometry.
