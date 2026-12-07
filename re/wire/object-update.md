# Per-object physics update

This note covers independent objects in resident cells. The object advances
against the caller's clock, with its position in the current landblock's
metric frame. Motion and collision have independent state: motion supplies
the frame increment for a substep, and the collision transition commits
the final origin, cell and contact. See [motion selection](motion-tables.md)
and the [sphere transition](sphere-transition.md).

## Clock and activity

`CPhysicsObj::update_object` (VA `0x516810`) clears the active bit and leaves
the saved clock alone for an attached object, an object without a resolved
cell, or physics-state bit `0x01000000`. Otherwise, when the player is
present, an object at most 96 metres away is marked active. An object over
96 metres away is inactive unless the distance gate is disabled.
Activation (VA `0x510710`) ignores objects with state bit `0x1` and resets
the saved time to the current time on the inactive-to-active edge.

Subtract the saved update time from the current time in double precision.
An elapsed time strictly below the float32 value `0.0002f` (including a
clock rewind) or strictly above 2 seconds updates the saved time to the
current time and runs no substeps. The comparisons and widths are visible
at VAs `0x5168EE` and `0x51691F`.

For elapsed time below 0.2 seconds, run one substep. At or above 0.2, run the
first 0.2-second substep, then repeat while the remainder is strictly
greater than 0.2. Run the final remainder only when it is strictly greater
than 1/30 second. The 0.2 and 1/30 second constants are double precision
(initializers at `0x6FCB90` and `0x6FCB70`). Save the time actually
advanced, retaining any unused remainder for the next update. Pass each
substep duration as float32. The active test is repeated inside each
substep (VA `0x5161B0`).

## Proposed frame

`CPhysicsObj::UpdatePositionInternal` (VA `0x513730`) starts with the
identity local offset. Unless physics-state bit `0x4000` is set, advance the
part sequence into that frame, scale its translation by the object's scale
when on walkable ground, and otherwise clear the translation. Keep the
sequence rotation in both cases. The position manager adjusts the local
offset before it is composed with the current frame. State bit `0x4000`
suppresses the part sequence and inertial integration but still allows
position manager adjustment.

`CSequence::update` (VA `0x526780`) uses sequence velocity and omega for
the full interval when there is no clip. With a clip, its cursor update
(VA `0x5261D0`) applies the DAT root frame once per crossed integer frame
and integrates the sequence vectors for one absolute frame period. A
reverse crossing removes the root frame; the sign of elapsed time, rather
than the clip rate, determines the sign of the velocity and omega.
At a clip boundary the outgoing endpoint contributes when its rate is
opposed to elapsed time, and the incoming endpoint contributes when its
rate is in the same direction (VA `0x525EB0`). A zero-rate clip applies
the vectors for elapsed time only when its magnitude exceeds `0.0002f`.
The motion sequence advances its cursor and emits hooks as usual.

`CPhysicsObj::UpdatePhysicsInternal` (VA `0x5111D0`) handles world-space
inertial velocity and angular velocity after composing the motion frame.
Its scalar rules are:

- Compute speed squared and store it as float32. A nonzero speed above
  50 m/s is clamped to 50. When speed is zero, there is no inertial
  translation for this substep, even with gravity. An object on walkable
  ground with no movement manager also clears its active bit on this path.
- On walkable ground, project velocity onto the contact plane and apply
  friction only when its dot product with the normal is strictly below
  0.25 (VA `0x50F940`). Multiply by `pow(1 - friction, seconds)`.
  Physics-state bit `0x00800000` selects 1 below 1.25 m/s, 0.2 at or above
  2.5 m/s on a slope steeper than 10 degrees, and the object's friction
  otherwise.
- For the nonzero-speed path, clear velocity if the original (capped)
  squared speed minus `0.25f * 0.25f` is strictly below `0.0002f`.
  Add `velocity * seconds + acceleration * 0.5 * seconds^2` to the origin.
- In both paths add `acceleration * seconds` to velocity and rotate about
  the world-space axis `omega * seconds` (VA `0x5364E0`). The quaternion
  rotation is skipped when the vector's squared length is strictly below
  the square of `0.0002f`.

Acceleration has only a vertical component. It is `-9.8f` for physics-state
bit `0x400` and zero otherwise. Contact together with walkability overrides
gravity and clears inertial omega, except for physics-state bit `0x00800000`
(VA `0x511420`).

## Commit and carry

In `CPhysicsObj::UpdateObjectInternal` (VA `0x5161B0`), an object without a
Setup sphere commits only the rotation and zeros its cached velocity. An
object with a sphere does the same when all three proposed origin components
are within `0.0002f` of their saved components (inclusive, VA `0x50A9E0`).
On displacement, call the sphere transition. Physics-state bit `0x100`
faces the displacement, otherwise bit `0x00800000` faces nonzero inertial
velocity. An unsuccessful transition keeps the old origin, cell and contact
but commits the proposed rotation and zeros cached velocity.

A successful transition commits its position and contact plane. Cached
velocity is the actual displacement, including the change of landblock
origin when crossing its boundary, times the float32 reciprocal of the
duration. Contact and walkability remain separate. Recompute acceleration
and angular velocity after installing contact and walkability; signal the
walkability edge to the movement manager (VAs `0x515E30`, `0x511DE0`).
Use the carried plane on the next substep. A substep with no transition
leaves the carried contact unchanged.

### Collision feedback

The ordinary transition starts with the object's saved sliding normal,
when valid (`CPhysicsObj::get_object_info`, VA `0x512790`). Seeding
the slide projects it into XY and normalizes it. A horizontal length
strictly below `0.0002f` stores a valid zero vector (VAs `0x5109F0`,
`0x4524A0`). The transition reads stationary-fall bits in priority
order `0x40`, `0x20`, `0x10`, giving counts 3, 2, 1 respectively,
or zero when all are clear (`CPhysicsObj::transition`, VA `0x5138C0`).
When the integrated velocity points away from the saved contact with
a normal component strictly above `0.0002f`, seed that plane as last
contact only (VA `0x510080`). This allows a reflected body to leave
support while retaining the plane for rollback.
The last-contact initializer writes the cell id to the current-plane
slot (VA `0x50F3F1`). Rollback reads the last-plane slot, which can
still hold an id from a previous use of the transition pool
(VA `0x50B60C`). The core deliberately keeps the supplied fallback
plane paired with its own cell id.
A failed airborne primary-sphere BSP adjustment clears the last plane
and requests zero velocity if that plane was valid. On that route it
leaves collision-normal selection to the validator. Without a last
plane it records the obstruction normal (VAs `0x50C4A7..0x50C4E9`).

- The collision normal is independent of contact and persists across
  the sweep's internal steps. Before each insertion the transition
  consumes the old slide for offset projection and clears its validity.
  A slide that does not oppose the increment is cleared even when
  insertion is skipped. After validation, a valid collision normal
  produces a valid horizontal sliding normal by the same XY projection
  and normalization (VAs `0x50AE40`, `0x50AB30`, `0x50B540`).
- With ordinary gravity enabled, validation resets the stationary count
  on progress. An OK insert counts as progress if the cell changes or
  the frame changes. The fixed-orientation sweep compares each origin
  component with inclusive `0.0002f` tolerance (VAs `0x424E90`,
  `0x424F40`). A rollback that recovers the last plane counts as
  progress if the transition's walkability bit was set before
  validation (VA `0x50B618`). A sweep seeded with last contact only
  begins with that bit clear, even for a walkable fallback plane.
  A rollback with a valid last contact
  requests zero inertial velocity even if the plane cannot be recovered
  (VAs `0x50B5AF`, `0x50DAB0`, `0x511EC0`). The setter preserves
  a velocity already within `0.0002f` of zero in all components and
  reactivates a non-static object.
- Without progress, the gravity count advances from zero to one,
  from one to two, then to three. At three, install a walkable plane
  with up normal at the bottom of the committed primary sphere, in
  the committed cell. Supply an up collision normal if the previous
  substep lacked contact. This replacement happens after the
  validator derives its slide, so the slide still records the
  preceding obstruction. A nonzero counter ends the sweep as soon as
  validation returns, even if more internal steps were planned
  (VAs `0x50B6E9..0x50B812`, `0x50CB4F`).

On a successful commit, copy slide validity and the slide normal, then
apply the collision response to inertial velocity after integration.
The cached velocity still represents actual displacement over the
substep. A skipped or rejected sweep leaves saved slide and stationary
state alone. For stationary count two or three, zero inertial velocity.
Save one and two for the next sweep, and clear the saved count for zero
or three. For counts below two, a valid collision normal affects velocity
if either the previous or new state is off walkable ground, or if
physics-state bit `0x00800000` is set. Under that condition, the
inelastic bit `0x20000` clears all components. Otherwise let
`dot = (vz*nz + vy*ny) + vx*nx`. If it is strictly negative, add
`-(1 + elasticity) * dot * normal` to velocity. Retail defaults
elasticity to `0.05f`. Its arithmetic keeps the dot and correction
scale live through the X addition, while storing the Y and Z
corrections as float32 before adding them (VAs `0x512EF0`,
`0x515E30`, `0x515280..0x51549F`). Object collision notifications
and lost-cell handling are outside the resident sweep.

## Server corrections for remote objects

`SmartBox::UnpackPositionEvent` (VA `0x454360`) checks the instance
stamp before calling `SmartBox::HandleReceivedPosition` (VA `0x454070`).
Updates for an unknown or future instance can wait in the object
registry. For a known instance, accept only a strictly newer position
stamp and reject an older teleport stamp before changing the cached
position stamp. Stamp order uses the ordinary unsigned comparison when
the absolute difference is below 32768, and its inverse at or above 32768
(VAs `0x451B10`, `0x451B50`). Equal stamps are never newer.

Once accepted, clear any parent. `CPhysicsObj::MoveOrTeleport`
(VA `0x516E30`) applies the following rules, in order:

1. With a newer teleport stamp or no resolved cell, clear interpolation
   and other movement targets and place at the received frame. A
   remote teleport does not zero inertial velocity.
2. With the same teleport stamp and no packet contact, consume the
   position stamp without correcting position.
3. For a packet with contact, interpolate when the player was strictly
   closer than 96 metres on the last update. Keep the current heading
   when driving a MoveTo. Otherwise clear interpolation and place
   immediately.

The packet contact bit selects the correction path. It is not a contact
plane. Placement uses the destination's geometry (`SetPositionSimple`,
VA `0x516DB0`). The core calls its caller's placement resolver with the
destination frame. The resolver supplies the resolved cell and optional
contact and walkability. It can reject a position whose geometry is
unavailable. Pending interpolation keeps a failed snap for later ticks.
The core never supplies the [PositionPack wire velocity](physics-messages.md#positionpack)
to either placement or interpolation. The VectorUpdate stream stores
linear and angular velocity separately for the same instance when its
own timestamp advances (`SmartBox::DoVectorUpdate`, VA `0x452200`).
Setting velocity clamps the length to 50 m/s and activates a non-static
object, resetting its clock to receipt time when it was inactive.

### Queue and blending

`InterpolationManager::InterpolateTo` (VA `0x556740`) enqueues a position
node. For the large-jump test measure the distance from the preceding
position node, or from the current object position if the queue has no
position tail. Strictly over 100 metres outdoors or 20 metres in an
interior sets the failure counter to four, so the next substep attempts
an immediate snap. This branch uses the currently saved keep-heading
flag before enqueuing. Outdoor and interior thresholds are returned by
`CPhysicsObj::GetAutonomyBlipDistance` (VA `0x50F640`).

For other nodes, if the distance from the current object pose is at most
0.05 m, discard the queue. Apply the received heading while preserving
the object's pitch unless the request keeps its heading. Otherwise drop
any consecutive tail nodes strictly closer than 0.05 m to the new point.
Drop old head nodes until inserting the new point leaves at most 20.
Update the keep-heading flag for this request.

`InterpolationManager::adjust_offset` (VA `0x556950`) acts only when the
current object has contact and the head is a position node. Below 0.05 m
to the head, complete it and retain this substep's motion frame. Otherwise
compute the full target rotation and displacement in object-local space
(`Position::subtract2`, VA `0x5566B0`), including landblock rebasing.
Cap the displacement to the substep duration times twice the motion
interpreter's chosen maximum speed. If that doubled speed is below
`0.0002f`, use 7.5 m/s. Keep the full relative rotation even when distance
is capped. With keep-heading, clear the relative heading while retaining
its pitch. The corrected local frame replaces the motion frame before
the inertial pass.

Accumulate substep time and count. On the fifth contact substep, compare
the distance gained with `0.0002f` and the average speed with 30 percent
of the interpolation speed. An active sticky target bypasses this
progress failure check. On failure, complete the head if the remaining
distance is strictly below 0.2 m. Otherwise discard the head, count a
failure, and save that position as a snap fallback if there is no next
position. On progress, reset the interval counter and save the current
distance. The first head starts with a baseline distance of 999999 m.
Completing a node resets the interval and seeds the next head's baseline
from the current object pose (VA `0x5565C0`).

After the sweep, `InterpolationManager::UseTime` (VA `0x556B40`) snaps to
the last queued position when four failures have accumulated. If the
queue becomes empty after a failure, snap to the saved fallback even
with fewer than four failures. Reset the queue and progress only after
placement succeeds. Retail also accepts non-position interpolation
nodes internally. The remote UpdatePosition path above only enqueues
position nodes.

## Sticky target and distance constraint

PositionManager applies interpolation first, sticky correction second, and
constraint attenuation last (VA `0x555DB0`). They operate on the same local
frame before inertial integration. The post-step order is interpolation,
constraint (no tick work), then sticky timeout (VA `0x555D80`).

`StickyManager::StickTo` (VA `0x556330`) removes the old target, stores the new
target id and radius and starts a one-second deadline on the outer client
clock. Target height is unused. The tracking request uses context 0 and
the two sampling arguments 0.5 and 0.5. Removal clears the tracking request
and cancels MoveTo with error `0x36` (VAs `0x556020`, `0x510CC0`). A matching
successful target sample enables the correction and provides a fallback
position. An unmatched id is ignored. A matching failed sample removes
the target (VA `0x5563A0`). Successful samples keep the original deadline.
The expiration check runs after movement and removes the target only
when the outer clock is strictly greater than the deadline (VA `0x556230`).

`StickyManager::adjust_offset` (VA `0x556050`) works after the first
successful sample. Prefer the target's current resolved position over
the saved sample. Compute the offset in the actor's local frame, clear
Z, and normalize the horizontal result unless it is too small
(`0.0002f`). The signed distance is the 3D world-space length less the
two radii and `0.3f`. Despite the routine's name, the disassembly of
`Position::cylinder_distance_no_z` (VA `0x5AA960`) includes Z. The speed
is five times the unadjusted motion interpreter maximum, or 15 m/s if
the result is below `0.0002f`. If speed times elapsed is less than the
absolute signed distance, use the positive step. Otherwise use the
signed distance, which can move the object away at close range. Replace
the local translation with this directed step, whether or not there is
contact. For rotation, take the difference between the world heading
to the target and the actor's heading, zero it for absolute differences
strictly below `0.0002f` degrees, and add 360 degrees if it is below
`-0.0002f`. Set this heading on the local frame.

**First correction after MoveTo**

Target registration sends a synchronous update for a new observer and only
updates the sampling parameters when the observer already exists (VA
`0x51B360`). The registration and sample callbacks identify the branch.
A live Misshapen Mite chase confirmed the new-observer path: the successful
sample initialized the sticky manager before registration returned. Its
first following physics substep received zero animation translation, produced
a 0.653 m sticky offset and committed the correction on that substep.

The v3 outdoor capture shows a remote MoveTo ending in Ready at publication
24644. The core immediately seeds a sticky sample from the stationary player.
At 24646 the first position difference comes from a 0.110 m sticky offset,
with zero animation translation and zero interpolation offset. Retail reaches
the same position one physics update later, and both traces agree again at
24650. The live trace exercised immediate correction. The v3 startup and tick
records omit the sticky registration, first sample and requested offset
needed to distinguish delayed initialization from a different sweep input.

`ConstraintManager::ConstrainTo` (VA `0x556E60`) sets the accumulated
offset to the actor's 3D distance from the supplied reference. A remote
position correction refreshes the constraint at the resulting actor
pose. The start and maximum distances are 10 m and 50 m outdoors,
or 5 m and 20 m indoors, based on the actor's cell (VAs `0x50F690`,
`0x50F6E0`). For a constrained actor with contact, leave the incoming
translation unchanged through the start distance, multiply by
`(max - offset) / (max - start)` between start and max, and zero it at
or beyond max. Without contact, leave it unchanged. Accumulate the
length of the resulting local translation even when airborne or when
the subsequent sweep prevents that movement (VA `0x556DA0`). Rotation
is unchanged. The fully-constrained query compares the saved offset
strictly above 90 percent of max (VA `0x556CF0`). Clearing the constraint
only disables attenuation, so this query can still report the saved
distance until the next constraint (VA `0x556CE0`).

A remote teleport cancels MoveTo with error `0x3C`, clears the sticky
subscription and constraint, and stops interpolation before attempting
placement (VA `0x5159D0`). The tracking owner consumes the manager's
subscription and MoveTo cancellation events.
