# Retail transition object collision

This extends [sphere transitions](sphere-transition.md) and
[two-sphere moving bodies](transition-bodies.md) to objects resident in the
discovered cells. The same object can appear in more than one cell's shadow
list. The object transform is independent of the cell in which it is visited.

## Dispatch and collision order

| Candidate | Retail collision order |
|---|---|
| Landcell | Terrain, attached building exterior BSP, shadow objects |
| EnvCell | Cell physics BSP, shadow objects |
| Shadow object | Physics parts if it uses BSP collision, otherwise Setup cylspheres if present or Setup spheres |

`CLandCell::find_collisions` (VA `0x533AA0`) and
`CEnvCell::find_collisions` (VA `0x52CD10`) continue to the next stage
only if the previous stage returns OK. The attached building check is
`CSortCell::find_collisions` (VA `0x534DE0`), which dispatches the first
physics part of the building and sets the building-check bit during the
call (VA `0x6B6240`). This check can affect the transition even when its
entrance admits no EnvCell. During clearance, an attached building
with a path already marked as touching interior cells cannot use the
solid bit in a leaf to establish a collision. Its polygons still
participate (VA `0x53B1A0`).

`CObjCell::find_obj_collisions` (VA `0x52C360`) visits shadow-list entries
in their order, skips the moving object and children with a parent, and
stops on the first non-OK result. Initial placement skips this pass.
Clearance used inside an ordinary transition is a separate insert mode.
In the core, resident rows for wire objects retain their object ID so a
sweep or destination clearance can skip every row belonging to its mover.
DAT scenery remains anonymous and participates normally.

`CPhysicsObj::FindObjCollisions` (VA `0x50FB20`) selects the physics-part
path for the ordinary solid object with state bit `0x10000` set. Otherwise
visit the object's Setup primitives in stored order. A nonempty cylsphere
array takes precedence over the sphere array. The path omits gameplay
exceptions for missiles, ethereal objects and allegiance or combat
filtering. The sweep's resident input describes ordinary solid objects
eligible for this mover's collision pass.

## Physics parts

`CPartArray::FindObjCollisions` (VA `0x518CB0`) visits non-null parts in
array order. `CPhysicsPart::find_obj_collisions` (VA `0x50E3A0`) skips a
part without a GfxObj physics BSP. It uses the part's Z scale as a uniform
collision scale. Convert both sphere centres and the previous centres
into the part's unscaled local frame. Divide both radii by the same
scale and cache world up in the part frame. Use the GfxObj physics
bounding sphere stored at the BSP root for the first overlap test
(`CGfxObj::find_obj_collisions`, VA `0x535440`; `BSPTREE::GetSphere`,
VA `0x53A540`). Accept when squared centre distance minus squared sum
of radii is strictly less than `0.0002f`. If either moving sphere
passes, run the same physics BSP collision query as an EnvCell, with
the part scale. Apply local displacements with rotation and scale.
Retail converts the contact plane into the active check landblock
frame first, then multiplies the resulting plane constant by the part
scale (VAs `0x53B119..0x53B167` and `0x53B32A..0x53B34E`).

## Primitive setup shapes

The sphere and cylsphere wrappers (VAs `0x538D10` and `0x53C650`)
scale the Setup centre or low point and place it in the active check
landblock frame. Radii and cylinder heights use the same object scale.
A cylsphere uses the transformed low point but remains upright in
the common world frame.

The resident object's creature predicate is item type bit `0x10`
(VA `0x58D220`). In the bare Setup sphere path, the physics dispatcher
passes that predicate to the sphere test. A creature sphere still
participates in clearance and the ordinary collision pass. It
contributes no supporting contact during step-down, the walkable probe,
or the retry of a primary airborne collision (VAs `0x50FB20`,
`0x5387C0`). The rule is specific to the sphere path.

In the v3 patrol capture, the queued correction for 0x8000532F at
publication 43011 resolves to EnvCell 0xB687013E without contact. The
support probe crosses a sphere of 0x80005338 in the lower room. Treating
that sphere as support moves the actor into the lower EnvCell and
changes both actors' subsequent landings.

In both primitive tests the horizontal reach uses the **primary**
moving radius even when the tested centre belongs to the second
sphere. Store the reduced combined radius as float32. The sphere
test uses the squared three-dimensional centre distance and includes
equality (`0x537720`, `0x5387C0`). The cylinder test first uses squared
XY distance and includes equality. Then use the tested moving
sphere's own radius for the inclusive vertical check:
`abs(relativeZ - height / 2) <= height / 2 + movingRadius - 0.0002f`
(VA `0x53B5E0`). This uses a cylindrical XY test even near the top and
bottom ends.

During clearance, reject on the first overlap. In a grounded ordinary
pass, a first-sphere overlap attempts a step-up. A second-sphere-only
overlap slides using that sphere's displacement. In the airborne
ordinary pass, a first-sphere overlap may start a support probe. An
upper-sphere-only overlap uses the point response and may adjust the
check. The sphere and cylinder routines have distinct support and
contact-normal calculations.

The sphere's step-up height check compares the requested step-up height
with the sum of radii minus the candidate relative Z
(`CSphere::step_sphere_up`, VA `0x538640`). A permitted step uses the
previous primary centre minus the obstacle centre as its normal input.
The sphere slide uses the corresponding previous centre, normalizes
that displacement from obstacle centre, and slides the tested moving
sphere with that normal (VA `0x538750`). A small normal length gives
Collided. The ordinary airborne point response also records the
normalized previous-centre direction when available, then returns
Collided (VA `0x537F70`). The state-bit `0x40` response instead solves for
the time of impact and can adjust the frame. The primary airborne overlap
records the previous-centre direction and enables the support retry with
slope allowance `0.0871557f` (VA `0x5386E0`).

The cylinder's step-up height compares against the cylinder's top plus
the tested moving radius minus the candidate centre height
(VA `0x53C070`). Its collision normal starts with the previous centre in
the active landblock frame (VA `0x53B8B0`). From beyond the cylinder's XY
reach, use the radial XY direction and zero Z. From within the XY reach,
use the vertical direction opposing the centre's change in Z. The
point-response path can back the candidate up to an intersection with
the cap or radial boundary (VA `0x53BA10`). Primary airborne contact
enables the same support retry and permissive slope as the sphere
(VA `0x53C130`).

The airborne sphere retry compares the exit root numerator to `1.0`
before dividing by squared reverse-motion length. If it is greater,
the retry uses the entry root numerator instead (VAs `0x5389DC..0x5389F3`).
The retry then multiplies the reverse motion by its
intersection fraction before rounding each offset component to
float32 (VA `0x538A29..0x538A50`). The cylinder rounds the fraction
first (VA `0x53C32B..0x53C333`). A premature sphere fraction store
can change the check centre by one ULP and move the plane obtained
from a later step-down beyond the plane comparison budget.

During a step-down probe either moving sphere can trigger a primitive
overlap. The support correction uses the first sphere's centre, radius
and relative coordinates even if only the second triggered the overlap.
For a sphere, solve a vertical lift to the upper hemisphere at the
first sphere's XY position using the full sum of radii. Use the
normalized centre separation after lifting as the contact normal.
Reject the support if that normal's Z is at or below the walkable
allowance. The plane passes through the obstacle sphere's surface at
that normal (VA `0x537A60`).
For a cylinder the support plane is horizontal at its top and the lift
puts the primary sphere's low point there (VA `0x53B710`). Both probes
tighten the remaining step fraction. The new fraction must be strictly
less than the old one and at least `-0.1`. Both record the contact cell
as the active check cell. Primitive support sets the contact's water
flag even for solid objects. That flag suppresses the pre-step lift
in `CTransition::adjust_offset` (VA `0x50AE40`).
