# Force placement for hooks, storage and corpses

## Selection

The [destination placement](destination-placement.md) entry resolves a
visible cell before it checks object class. In
`CPhysicsObj::SetPositionInternal` (VA `0x5166D0`), a missing destination
follows the lost-cell path. With a destination and a weenie owner, virtual
slots `0x74`, `0x78` and `0x7C` test hook, storage and corpse in order.
The first true callback selects `ForceIntoCell` (call at `0x516758`).
A missing owner or three false answers selects ordinary placement.

| Predicate | Retail routine | Inputs |
| --- | --- | --- |
| Hook | `ACCWeenieObject::IsHook` (VA `0x58D490`) | Public hook type is nonzero and the accepted item-type mask differs from `TYPE_SELF` (zero). |
| Storage | `ACCWeenieObject::IsStorage` (VA `0x58DA10`) | A valid public weenie class id equals the storage id for enum `0x10000001` in category `0x0C` of the installed enum-to-id maps. The invalid id takes the false branch before the lookup. |
| Corpse | `ACCWeenieObject::IsCorpse` (VA `0x58D710`) | Bit 13 (`0x2000`) of the public description flags is set. |

The native object owner can classify its public description and supply the
storage class id from its data provider. With no usable storage mapping,
the hook and corpse predicates still apply. A generic container, an item
sitting on a hook, and a creature without the corpse flag do not qualify
by those traits alone.

## Commit

`ForceIntoCell` (VA `0x516160`) returns a missing-cell error when called
with a null cell. Otherwise it installs the supplied frame through
`set_frame` (VA `0x514B90`), which also updates placed parts and children.
The frame here is the frame after destination lookup. Outdoor lookup can
rebase the origin into a new landblock. Indoor lookup transforms the first
placement sphere's centre to select a visible child, without shifting the
frame within that block. With a different cell, change membership
(VA `0x513E90`) and refresh cross-cell shadows (VA `0x515D30`). With the
same cell, install the frame without rebuilding membership.
Retail cell entry (VA `0x5119A0`) registers an object with a part array,
updates its cell id and propagates membership and lights. The core models
the resulting cell id for placed world objects.

The force branch returns before initial sphere validation, object overlap
clearance, ring search, and step-down support. It does not replace the
contact plane, its cell or water state, walkability, sliding normal, or
stationary-fall state, and does not perform the ordinary placement
velocity and acceleration response. Carry those values even across cell
changes. This rule applies when a correction reaches placement, including
an interpolation snap. Earlier stamp and interpolation selection still
apply.

If the destination's geometry is unavailable, an accepted direct correction
uses the [lost-cell path](lost-cell-placement.md). A queued snap remains
available for its own retry. The core commits
the resolved cell, origin and received rotation of supported position
corrections. Retail frame handling for malformed heading data and
retail's part and shadow-list operations are outside this placement seam.

Compare ordinary and force-eligible objects at the same obstructed pose,
and at a pose resolved through an interior visible child. Compare accepted
cell and carried contact state exactly, and the resolved frame using the
stage 3 placement tolerances.
