# Retail sphere transition pilot

This note describes the ordinary single-sphere transition in the 2015 client.
The pilot uses dry outdoor land cells and the cells of one building. Supply an
already-resolved start cell, a start and target frame of the same orientation,
the sphere's centre relative to the object, radius and step heights, and the
initial contact state. It excludes ethereal objects, viewers, missiles, water,
restrictions, shadow objects and optional cliff-edge avoidance (object-info
bit `0x200`). The transition consumes a target position. The runner can obtain
it from start plus velocity times a fixed time interval.

## State and precision

| State | Value | Meaning in a transitional insert |
|---|---:|---|
| OK | 1 | Accept a check position or continue gathering its cells. |
| Collided | 2 | End the collision pass. The outer validator can restore the current position. |
| Adjusted | 3 | A routine moved the check position. Recheck it. |
| Slid | 4 | A routine moved the check position along a collision surface. Ordinary collision passes clear current contact before retrying. |

The sphere path carries the current committed frame and a separate check
frame. It caches the current sphere centre, check sphere centre and check
sphere low point. The low point is the object's transformed local
`centre - (0, 0, radius)` (`SPHEREPATH::init_sphere`, VA `0x50D140`).
For the fixed upright orientation of the pilot this is the same as
subtracting the radius from the check centre's Z. A check-frame translation
moves both cached check points and invalidates the cell array
(`SPHEREPATH::add_offset_to_check_pos`, VA `0x50A7E0`).
Accumulate a supplied offset in the cached sphere centre independently
of the check origin (`SPHEREPATH::cache_global_sphere`, VA `0x50D2E0`).
Rebuild the cache from the frame after validation or restoration
(`0x50B540`, `0x50BBD0`). Rebuilding after every offset can change
terrain contact at the tolerance boundary.

Contact and walkability are distinct. Object-info bit 0 means a contact
plane exists and bit 1 means it is walkable. Distinguish the cell id of
the check or committed position from the cell id recorded with the
contact plane. Preserve the current and last-known contact plane and
the collision and sliding normal separately.

The shared small-movement tolerance is the float32 value `0.0002f`.
Apply exact discrete comparisons at the stated boundaries, including
their equality cases. The x87 instructions often compare an expression
before its float32 store. Keep the multiplication and addition order at
a boundary when reproducing it, especially the squared length and the
order `(z * nz + y * ny) + x * nx` used by the contact checks. A
continuous comparison tolerance belongs to the differential's output
comparison. Use the original thresholds for retail branches.

## From a target to check positions

1. `CTransition::find_valid_position` (VA `0x50CDE0`) dispatches insert
   type 0 to `find_transitional_position` (VA `0x50C8C0`). This path
   fails if it has no begin cell. The other entry point is for placement.
2. `calc_num_steps` (VA `0x50AB80`) calculates the displacement from
   begin to end in a common landblock frame. For an ordinary object
   with positive radius, divide its length by the sphere radius.
   For a ratio above one, the number of steps is its ceiling and each
   step is the displacement divided by that integer. Otherwise a
   nonzero displacement takes one step, and a zero displacement
   takes zero steps. The zero-step path restores the current check
   position, rebuilds its cell array and succeeds.
3. For a step, project the increment off an opposing sliding normal.
   With contact but without that slide, use the normal projection for
   an increment whose dot product with the contact normal is non-positive.
   A positive dot product keeps X and Y and solves Z on the plane if
   `abs(normal.z) > 0.0002f` (`Plane::snap_to_plane`, VA `0x50A720`).
   With both contact and an opposing slide, project it onto the
   line given by the cross product of the two normals, or use zero if
   the line cannot be normalized. Before applying the increment, a dry
   contact plane with a known cell can also lift a penetrated sphere
   centre to its radius above the plane when the vertical correction
   is smaller than the radius (`adjust_offset`, VA `0x50AE40`).
4. The ordinary path stops if the adjusted increment's squared length
   is strictly less than the square of the float32 constant
   `0.0002f` (VA `0x50CA55..0x50CA87`). The x87 code forms both
   squares before comparing them.
   If it is the first step the call returns failure. Otherwise it
   returns the result of the last completed step. For a full step,
   clear the sliding-normal and contact flags, move the check frame,
   recache the sphere and run `transitional_insert(3)` (VA `0x50C1C0`).
   Then call `validate_transition` (VA `0x50B540`).
5. The validator commits the check frame and cell on OK, then seeds
   the next check from that frame. Results 2 through 4 restore the
   current frame and rebuild its cell array. They may recover the
   last-contact plane when the current centre has absolute plane
   distance strictly below `radius + 0.0002f`. They supply an up
   collision normal if none exists and convert the result to OK
   after the restore. Therefore an OK return alone does not imply
   displacement. The validator copies any collision normal to the
   sliding state and derives the next contact and walkability bits.
   A dry ordinary contact is walkable when `normal.z >= walkableZ`
   (`CPhysicsObj::is_valid_walkable`, VA `0x510000`).
   The initializer at `0x70E830` stores the float32 cosine of the
   double at `0x7E6D08`, which gives `0.66417414f` in this build.

## Cell list and collision order

The active check cell gets the first collision pass. The outer
`transitional_insert` loop (VA `0x50C1F4..0x50C40A`) gives each
`insert_into_cell` call its full retry limit. The inner loop
(VA `0x50A960..0x50A98B`) calls the collision virtual at slot
`0x88` and retries Adjusted and Slid. Slid clears current contact.
An OK active pass visits the other cells in
list order (`check_other_cells`, VA `0x50B920`). Skip the active
cell and absent cell objects. That pass stops on Collided, Adjusted
or Slid. Both Slid branches clear the current validity and water
flags (VAs `0x50A97A`, `0x50B9C0`). The last-known plane is
still available to validation.
The [deferred second-sphere slide](transition-bodies.md#building-collision-order)
retains current contact through its retry.
When the pass completes, it rebases the check frame to the selected
position cell.
Keep the collision pass and cell selection separate, because a
candidate can affect the sphere without owning its centre.

`CObjCell::find_cell_list` (VA `0x52C0F0`, path wrapper
`0x52C570`) starts with the saved check cell. An outdoor id has a low
half below `0x100`. Outdoor land is arranged in 8 by 8 cells per
landblock. Coordinates are 24 metres per cell and 192 metres per
landblock. Given global cell coordinates, the id's high bytes are
`(x / 8, y / 8)` and its low half is `1 + 8*(x % 8) + y % 8`.
The valid global cell range on each axis is 0 through 2039.
`LandDefs::get_block_offset` (VA `0x43E7D0`) subtracts the source
landblock coordinates from the destination's and scales by 192.
Subtract that vector to express a point from the source in the
destination frame.

For an outdoor sphere, add its centre's cell first. Let `x` and `y`
be the centre remainders in the cell. The east and north checks
use `24 - radius < remainder`, and west and south use
`remainder < radius`. Equality adds no neighbour.
Visit east and its north and south diagonals, then west and
its north and south diagonals, then north and south. A diagonal
requires both of its axis checks to pass. Omit any neighbour
with a global coordinate outside 0 through 2039. These checks
come from `CLandCell::add_all_outside_cells` (VA `0x534370`)
and `check_add_cell_boundary` (VA `0x533FA0`).

Cell transit can extend the list. Outdoors the land cell delegates
its building entry check via the sort cell (VA `0x534DA0`).
`CEnvCell::check_building_transit` (VA `0x52D1E0`) transforms
the candidate sphere to the entry cell's frame and adds it if the
cell BSP reports partial or full overlap. From an interior cell,
`CEnvCell::find_transit_cells` (VA `0x52D430`) examines its portals
in stored order. Test the sphere in a loaded neighbouring cell's
cell BSP. An outdoor portal admits outside cell discovery when
the sphere's signed distance to its portal plane is strictly
between `-(radius + 0.0002f)` and `radius + 0.0002f`.

For cell ownership use the first sphere centre. Walk the candidate
list and retain the last outdoor cell whose terrain polygon contains
the centre's XY projection in that cell's landblock frame
(`CLandCell::point_in_cell`, VA `0x533A80`). The first interior
cell that accepts the centre wins immediately and marks the path
as hitting an interior. Interior membership uses the
**cell** BSP
(`BSPNODE::point_inside_cell_bsp`, VA `0x53CF50`). Reject a plane
distance below `-0.0002f` and otherwise take the positive child.
No positive child is an inside terminal. The sphere version
(VA `0x53CFC0`) rejects at or behind `-(radius + 0.01f)`.
From above that cutoff to strictly below `radius + 0.01f`, the
result is partly inside, unless the positive child's result is
outside. At or above the upper cutoff continue to the positive
child. A missing child on this upper route means entirely inside.

## Dry outdoor terrain

`CLandCell::find_env_collisions` (VA `0x533C60`) tests the check
sphere's low point against the terrain. Convert low point and
sphere centre into the land cell's landblock frame first. In
`find_terrain_poly` (VA `0x533A30`), test the two terrain polygons'
XY projections in stored order and use the first containing
polygon. A point on a polygon edge is included
(`CPolygon::point_in_poly2D`, VA `0x538DA0`). The heights are
the Region table values indexed by the LandBlock record. The terrain
uses the same cell split as `datpipe/LandSplit.cs`
(`CLandBlockStruct::ConstructPolygons`, VA `0x532A50`).

The terrain walkability check (VA `0x50DAE0`) receives the selected
plane, sphere and terrain cell id. For dry land, define `gap` as
the signed plane distance of `(centre.x, centre.y, centre.z - radius)`.
The gap calculation keeps the vertical subtraction live through
the plane dot product (VA `0x50DC00..0x50DC27`).
It returns OK without a contact for `gap > 0.0002f`. For a gap
within the tolerance, record contact unless the object was on
walkable ground and the candidate normal fails that slope limit.
Ordinary checks also record the collision normal for previously
airborne objects within that tolerance (VA `0x50DDBD..0x50DDDC`).
For `gap < -0.0002f`, calculate a vertical check-position shift
of `-gap / normal.z` and return Adjusted if it can be applied.
A normal outside the ordinary slope limit while previously
walkable skips that correction unless in the step-down probe.
The probe records the contact, tightens its remaining fraction
and returns Collided for an invalid fraction. Its new fraction
must be strictly below the old one and at least `-0.1`.
Store the contact plane in the terrain's landblock frame and
associate it with that cell id. Terrain collision uses a
vertical low point, so a sphere-to-plane distance measured
from its centre is a different test on a slope.

## Building collision BSP and steps

`CEnvCell::find_env_collisions` (VA `0x52CD40`) clears the
obstruction-ethereal flag and caches both the candidate and
current sphere in the cell frame at unit scale
(`SPHEREPATH::cache_localspace_sphere`, VA `0x50D4A0`). Cache
the cell-local direction of global up as well. The collision
call is `BSPTREE::find_collisions(transition, 1.0f)`
(VA `0x53B1A0`). It dispatches placement clearance, the
walkable query and the step-down probe before its ordinary
sphere-vs-polygon branch.

- The ordinary query prunes by each node's bounding sphere.
  The sphere comparison (VA `0x5351E0`) accepts when the
  squared centre distance minus the squared sum of radii
  is strictly less than `0.0002f`.
  A split distances the candidate centre from the node plane.
  At or above `radius - 0.0002f` traverse positive only, and
  at or below its negative traverse negative only. In between,
  visit positive before negative and stop on the first forward
  hit (`BSPNODE::sphere_intersects_poly`, VA `0x53D790`).
- Leaves visit their polygon ids in stored order after the
  bounding-sphere test (VA `0x53E2E0`). Each polygon uses its
  plane and ordered vertices. Build the plane by normalizing
  the sum of triangle cross products anchored on vertex zero.
  Its constant is the negative mean of the vertex dot products
  with that normal (`CPolygon::make_plane`, VA `0x539110`).
  The X component uses the reciprocal length held in the FP register.
  Y and Z use the reciprocal after a float32 store.
- The polygon predicate (VA `0x539750`) projects the centre
  onto the face plane. Reject if its absolute plane distance
  exceeds `radius - 0.0002f`. The squared intersection-disc
  radius is the square of that reduced radius minus squared
  plane distance. A point inside all oriented edges is a
  hit. For a point outside an edge, the disc must reach its
  line and its projection must fall on the closed segment.
  The vertex test accepts when the squared distance from the
  projected centre to the vertex is at most the squared
  intersection-disc radius (VA `0x5399CF..0x5399F4`).
  Preserve the edge visitation order and the early outside-line rejection.
- A polygon overlap writes the polygon even if its normal
  does not oppose the movement. Only a strictly negative
  normal dot displacement returns a forward hit
  (VA `0x53A230`). A grounded sphere's forward hit attempts
  a step-up. An airborne sphere can enter the walkable
  adjustment path even on a back-side overlap, using the
  permissive slope allowance `0.0871557f`.
  - Airborne recovery also accepts a starting low point below a floor.
    Live `find_valid_position` checks with an independent transition and
    resident portal cells recover that overlap to the floor instead of
    restoring the original penetrating position. A recovery that crosses
    an interior portal can commit the adjusted position with contact
    cleared; the final contact-valid flag is authoritative, even when the
    collision scratch plane still describes the floor.
    `check_other_cells` (VA `0x50B920`) can find no cell containing
    the adjusted sphere centre. Outside a step-down probe, it preserves
    the check position's cell id and frame, clears the resolved cell
    pointer, and returns the collision pass's
    result. It does not turn an otherwise successful pass into a collision.
    Later substeps in that transition advance without another collision
    query while the resolved cell is null. Step-down instead rejects the
    missing cell. The live interior and entrance checks both finish with
    null resolved cells and nonzero position cell ids.
    Run the airborne recovery validation after that selection, including
    its contact requirement. Clearance succeeds immediately with a null
    resolved cell. Without recovered contact, the airborne attempt still
    rolls back; a null selection alone must not let an unresolved wall
    overlap through. Rollback restores the committed resolved-cell state
    as well as the position before the next substep.
   - BSP collision converts each sphere's object-local centre from the
     candidate pose into the BSP frame on every pass. It separately
     converts the same offset from the committed pose for displacement.
     The landblock-space sums are rounded before the BSP-frame conversion
     (VA `0x50D4A0` calls `0x452830`). The cached landblock-space sphere
     used for cell discovery is advanced by movement and can round
     differently. A shallow airborne adjustment can amplify that rounding
     in the horizontal landing position.
- Step-up (VA `0x50C0E0`) snapshots the check frame, clears
  contact, and invokes step-down from the obstruction.
  A walkable object uses its own step-up height and the
  ordinary walkable slope limit. Otherwise it uses
  `0.04f` and `0.0871557f`. The failed attempt restores the
  saved check frame and runs the step-up slide
  (VA `0x50CE80`). The slide clears current contact and
  uses the previous contact plane with the obstruction normal.
  In `CSphere::slide_sphere` (VA `0x538180`), record the
  obstruction normal. Compute displacement between the
  current and check sphere centres in a common landblock
  frame. For a cross product of the two normals with
  squared length at least `0.0002f`, project displacement onto
  that line. A projected squared length below `0.0002f`
  returns Collided. Otherwise apply the difference between
  projected and original displacement and return Slid.
  A smaller cross product uses the obstruction plane alone
  unless the normals oppose. Opposing normals return
  Collided and can use normalized reverse displacement
  as the collision normal.
- Step-down (VA `0x50BD70`) starts with fraction one. A
  stand-alone step-down lowers the check frame by the probe
  distance. A step-up probe leaves the check frame in place.
  The probe runs `transitional_insert(5)` and succeeds only
  with contact at or above the selected slope limit. It then
  validates clearance by temporarily entering placement
   mode and running `transitional_insert(1)`. A grounded
   step probe retains the previous contact bit through clearance
   (VA `0x50BE79..0x50BE93`). Terrain uses that bit before
   recording a collision normal (VA `0x50DDBD..0x50DDDC`).
   In an ordinary horizontal transition without contact, the outer
  insert attempts a stand-alone step-down when the object
  was grounded, has a check cell, and enables stepping.
  With one sphere it replaces a requested distance above
  twice the radius by half the radius (`0x50C35B..0x50C377`
  multiplies the radius by `0.5f` before the call).
  BSP support uses the active check position's cell id and
  landblock frame, even when a different cell supplies the polygon
  (VA `0x53B119..0x53B167`, also used in the airborne adjustment).
- The BSP placement clearance checks leaf solidity and
  polygon overlap (node VA `0x53D850`, leaf VA `0x53E350`).
  With a sphere straddling an internal plane, visit
  positive before negative. Only the child on the centre's
  side inherits the flag that allows the solid bit to
  establish a hit; zero plane distance uses the positive
  side. A leaf with no polygons returns clear. Otherwise a
  flagged solid leaf collides. For other leaves, use the
  same polygon overlap predicate without a direction test.
- A BSP step-down (VA `0x53AF70`) looks for a walkable
  polygon using a local displacement of
  `-up * stepDistance * remainingFraction` at unit scale.
  A walkable face requires `dot(normal, localUp) > allowance`
  (VA `0x53A2A0`). Equality here differs from the final
  contact normal test. The leaf scans all polygons that
  tighten the fraction. The changed sphere is transformed
  back to move the check frame, and the transformed face
  plane becomes contact. No edit leaves the result OK.
- The sphere-to-face adjustment (VA `0x538F50`) rejects
  `abs(dot(normal, displacement)) <= 0.0002f`. If the dot is
  negative, divide signed centre-plane distance minus radius
  by that dot. Otherwise divide negative radius minus the
  signed distance by that dot. Call the quotient `t`.
  Accept only if `(1 - t) * oldFraction` is less than
  `oldFraction` and at least `-0.5`. Move the candidate sphere
  by `-t * displacement` and set the tightened fraction.

## UpdatePosition velocity

The stores in `PositionPack::UnPack` copy its own velocity
fields over the wire bytes when the flag is present. This leaves
the stack fields indeterminate. The ordinary UpdatePosition
handler never consumes their contents.

- At `0x4543E9`, `SmartBox::UnpackPositionEvent` takes the
  address of those fields and passes it to
  `SmartBox::HandleReceivedPosition` (`0x454070`). After the
  instance and position timestamp checks, the remote branch
  forwards the pointer at the call to
  `CPhysicsObj::MoveOrTeleport` (`0x4542ED`).
- The player branches leave that argument unused. They can
  force a position while preserving heading, constrain or
  interpolate an ordinary position, or teleport. On the
  teleport branch a separately constructed zero vector is
  passed to `CPhysicsObj::set_velocity` at `0x454254`.
- `MoveOrTeleport` (`0x516E30..0x516F38`) returns with
  `ret 0x10` and leaves the fourth stack argument unused.
  For a newer teleport stamp or an object without a cell it
  invokes the teleport hook and sets the position. For an
  ordinary accepted update with contact it interpolates below
  a player distance of 96 metres. Otherwise it stops
  interpolation and sets the position directly. Both
  branches leave velocity to the existing simulation.
- Preserve `WireVelocity` and its presence in a decoded
  message for inspection. Keep it out of the physics
  application path. The distinct VectorUpdate message
  provides its own velocity input.

## Differential boundary

Compare the function return, committed cell id, contact
presence, contact cell when valid and walkability exactly.
Compare the committed XYZ and valid plane components
within explicit floating-point tolerances. Record radius,
step heights, start and end frames and input contact details
on a mismatch. Use the installed DAT files locally.

The local runner needs an initialized retail transition and
equivalent core inputs for each case. Supply two terrain
polygons per land cell and the building's frame, cell BSP,
physics BSP and portal links. Preserve all candidate cell ids
and polygon order when setting up retail. Use the original
step, collision and cell-selection routines for the oracle.
The fast seed set should cover both neighbour directions,
first-triangle ties, building walls and the step and slope
thresholds. Bias the timed run to both sides of each threshold
and retain full inputs for any exact discrete mismatch.

For a live function check, the entry point is
`CTransition::find_valid_position` at VA `0x50CDE0`,
x86 thiscall, no stack arguments, a transition pointer in
ECX, and an integer result. A passive interceptor can capture
the existing pointer and observe the return on the game
thread. The committed position cell id is at offset `0xC4`
and XYZ at `0xDC`. The contact-valid word and contact cell
are at `0x288` and `0x29C`. Read the geometry and contact
inputs before the call. A replay requires an independently
initialized transition and live, correctly referenced
cells for the same inputs.
