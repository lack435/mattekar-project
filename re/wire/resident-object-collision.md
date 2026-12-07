# Resident object collision for native player movement

This note specifies the input to [transition object collision](transition-objects.md)
for an ordinary, solid player. Frames are in AC metres, relative to their
landblock even when the home cell is an EnvCell.

## Population and dispatch

- `CLandBlock::init_static_objs` (VA `0x531780`) visits LandBlockInfo stabs in
  DAT order. The record starts with its id, EnvCell count, and a counted
  sequence of data id and frame pairs. The frame origin selects the home land
  cell. A cell holds 24 by 24 metres, with low id `1 + 8*x + y`.
- `CEnvCell::init_static_objects` (VA `0x52CF60`) visits its static object
  records in DAT order, skips null ids, and uses the record's EnvCell as
  home. Neither loader transforms the saved frame by the cell frame.
- `CPhysicsObj::InitPartArrayObject` (VA `0x5131B0`) accepts a GfxObj or
  Setup record and caches the presence of a physics BSP on any part
  (VA `0x518C40`). A bare GfxObj gets a one-part Setup with identity
  placement (VA `0x520BB0`). A legacy id without a type byte is a
  translucent animation object with Ethereal and IgnoreCollisions set.
- For a server object, use the accepted physics descriptor and later
  placement, state, and appearance messages. The server state bit
  `0x10000` selects BSP dispatch even if no usable BSP part remains. Otherwise
  use Setup cylspheres if present, or its spheres. Ignore the mover itself and
  objects with a parent or no world placement. NoDraw alone leaves collision
  enabled. An ethereal blocker must be static with IgnoreCollisions clear.
  A static ethereal blocker uses the clearance query and is skipped in a
  step-down probe. A solid object's collision query still runs when only
  IgnoreCollisions is set (VA `0x50FB20`). Hide sets IgnoreCollisions and
  sends detection notifications while retaining the shadow (VAs
  `0x515760` and `0x52CA40`).

## Parts and membership

DAT objects start at placement `0x65`. A server physics descriptor supplies
its placement key when no movement stream replaces it. PositionPack can
change the placement key independently of the world position. Look up the
requested key, falling back to key zero (VA `0x519F00`). A GfxObj replacement
in the appearance uses the same part slot. Visit collision parts in Setup
slot order. Placement frames are already relative to the object. Scale the
local translation by the object's scale, then compose it with the object
frame (VAs `0x519B00` and `0x519C20`). The BSP's uniform collision scale
is the object's scale times the Setup's default Z scale for that part
(VAs `0x768900` and `0x50E3A0`).

### Animated physics parts

The BSP query uses the part's current world frame (VA `0x50E3A0`).
When the sequence holds an animation frame, `CPartArray::UpdateParts`
(VA `0x519C20`) composes that frame's part transforms with the object
frame. The same rule applies to an immobile object and to a clip held
at zero rate. The Setup placement supplies part frames when there is
no sequence frame. The GfxObj and uniform scale still come from the
part slot. The sequence samples the integer floor of its cursor
(VA `0x525570`). A shorter frame only updates the slots it contains.
A Setup cylinder or sphere uses the object frame.

For a closed ACE door with Setup `0x0200024F`, retail holds clip
`0x03000559` at frame zero. Its two solid `0x0100097C` leaves sit
about 0.84 m to either side of the door's origin and nearly in its
plane. The Setup's key-zero placement moves both leaves about 0.44 m
along the normal and rotates them. Using that placement makes a
grounded approach start sliding before retail does.

The static animation pass updates part frames without rebuilding the
object's shadows (VA `0x5148F0`). Test the updated part geometry in its
existing shadow slots. A subsequent object placement or movement can
recompute membership.

### Cell membership

Attach a shadow to each resident cell touched by the object's broad phase,
keeping its original frame and cell id in every row. Placed stabs with
cylspheres use those bounds when BSP dispatch is off. Other placed stabs,
and live BSP objects, use part bounds and begin traversal at the home cell
(VAs `0x515C00`, `0x515D30` and `0x511A90`). Live primitive objects
use cylspheres or the Setup sorting sphere. Outdoor part bounds cover the
rectangle of land cells in XY (VA `0x5340A0`). Interior traversal visits
portals in slot order and tests the destination cell's volume
(VA `0x52D6F0`). The transition's own candidate and collision-pass order
continues to determine which cell is visited first.

The membership pass uses the original DAT bounds. The outdoor and
interior part queries read the GfxObj box (VA `0x50E0D0`) and transform it
between rigid frames. The box retains its DAT size, while the part frame
already includes the scaled placement translation. The cylinder cell-list
overload (VA `0x52C600`) converts up to ten unscaled low points to block
space and copies their DAT radii into temporary spheres. The dynamic
sorting sphere uses its DAT radius as well (VA `0x52C5A0`). Collision testing
applies object and part scale and uses the actual cylinder height as
specified in [transition object collision](transition-objects.md).

Each cell appends new shadows, replaces a removed slot with the tail of the
same list, and tests from the first entry until a candidate returns non-OK
(VAs `0x52BE90`, `0x52BEE0`, `0x52C360`). Recomputing an object's
shadows after movement removes its old entries and appends its new ones.
A state-only change to blocking updates the existing entry; an object can
therefore occupy a shadow slot while ethereal.

A successful object sweep commits its pose and updates its shadows before
the next object advances (`CPhysicsObj::SetPositionInternal`, VA 0x515E30).
A correction that queues interpolation leaves the current pose in those
shadows. A recording's object events supply this order to the shadow
replay. Both the player and the other actors collide with the current
predicted pose of each resolved object. A wire pose supplies its initial
placement while there is no resolved pose.

Refreshing the resident list does not clear the mover's saved slide in
retail. Recorded steps keep that slide until the sweep consumes or
replaces it, using the rules in [object-update.md](object-update.md).

The moving body's transition context carries the object's identity and
player status (`CTransition::init_object`, VA 0x50A910). The local player
passes its current public description flags into the same overlap check
that already handles remote players.
