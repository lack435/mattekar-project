# Retail transition bodies

This extends the [single-sphere pilot](sphere-transition.md) for ordinary
transitions with Setup spheres. The same fixed upright orientation applies
throughout a sweep. Centres passed to the sweep are object-relative, already
scaled and oriented. Radius values are positive and measured in metres.

## Moving and stationary shapes

| Setup data | Retail use |
|---|---|
| Sphere array | The moving transition takes at most the first two spheres, preserving their order. |
| Cylsphere array | The object supplies these as obstacles when another object moves against it. |

`CPhysicsObj::transition` (VA `0x5138C0`) takes the sphere array from the
object's part array and passes its count and the object's float32 scale to
`CTransition::init_sphere` (VA `0x50A920`). `SPHEREPATH::init_sphere`
(VA `0x50D140`) caps the count at two and multiplies each centre component
and radius by that scale, storing float32 results. When the object has no
Setup spheres, the caller supplies the built-in one-sphere body at unit
scale. A Setup's cylspheres never stand in for that moving body.
`CPhysicsObj::FindObjCollisions` (VA `0x50FB20`) uses the resident object's
cylspheres in preference to its sphere array on the primitive obstacle path.
The obstacle queries belong with physics-object collision.

For both destination placement and movement sweeps, the transition
initializer stores the step-up and step-down distances in world metres
(VA `0x50DA00`). The part-array accessors (VAs `0x518C00` and
`0x518C20`) multiply the corresponding Setup heights by the current
part-array scale. Apply that scale before choosing the placement or
sweep probe depth, including the half-depth split for two spheres.

In the v3 outdoor and projectile captures, the newly created creatures
at EnvCell 0x7F030283 use scale 0.9. Their 2.075 m Setup step-down
height becomes about 1.868 m, so the first of the two probes drops
0.934 m. The unscaled depth would drop 1.038 m and put the 0.495 m
support sphere below the floor before it can register a contact.

## State and cell discovery

The first sphere determines substep length (`0x50ABBC`), cell ownership
(`CObjCell::find_cell_list`, VA `0x52C0F0`), the terrain low point and
recovery of old contact. Apply offsets to both cached check centres and
rebuild both centres from the frame at the same points as the one-sphere
path (VAs `0x50D210`, `0x50D2E0`).

For each sphere in array order, add its outdoor centre cell and apply the
ordinary neighbour tests (`0x534370`). Stop discovery if a centre falls
outside the world. The building entry check and a loaded EnvCell neighbour
admit the cell if either sphere overlaps its membership BSP (VAs `0x52D1E0`,
`0x52D430`). Either sphere spanning an outdoor portal admits outdoor cell
discovery for the whole body. An overlap of the second sphere alone never
assigns the committed cell.

## Building collision order

The building's physics BSP receives both spheres and the first sphere's
local displacement (`0x50D4A0`, `0x53B1A0`). Clearance checks the first sphere
then the second. Walkable and step-down probes test the first sphere for
support. The subsequent clearance check must pass for the whole body.

For an ordinary query with contact:

1. A forward hit on the first sphere attempts a step-up and uses the
   step-up slide on failure.
2. Otherwise, a forward hit on the second sphere slides immediately using
   the obstruction normal and the first sphere's world displacement.
   Use current contact when valid and last contact otherwise
   (`BSPTREE::slide_sphere`, VA `0x53ABB0`, calls the slide at `0x538180`).
3. If both forward tests miss, save the reversed normal of a second-sphere
   overlap for a deferred slide. Only when that sphere has no overlap, save
   the reversed normal of a first-sphere overlap for a deferred step-up.
   A single-sphere body returns OK after its forward test misses.

Defer the action until the other-cell collision pass returns OK and the
check position has its selected cell (`0x50C218..0x50C2DD`). The latest
deferred overlap from a visited cell takes precedence. A non-OK collision
result clears it. Step and clearance queries do not act on it. Use the
same step-up, restore and slide as for an immediate first-sphere hit.
The deferred second-sphere slide calls the sphere slide directly
(`0x50C2BD..0x50C2DD`). It uses the current contact if another cell supplied
one and retains it through the retry. The ordinary collision-return slide
branches clear contact, but the deferred slide jumps straight to the retry
counter at `0x50C3FB`, bypassing those branches.

Without contact, an overlap of the first sphere enters the existing airborne
walkable-adjustment path. Only if it has no overlap, test sphere two. An
overlap of sphere two records its normal and returns Collided directly.

For stand-alone step-down, a one-sphere body whose requested depth exceeds
two radii substitutes half a radius. A two-sphere body keeps the requested
depth. If it exceeds two first-sphere radii, make two consecutive half-depth
probes, stopping on success. The second probe continues from the first one's
check state. If both fail, use the ordinary failed-step restoration
(`0x50C356..0x50C4F9`).
