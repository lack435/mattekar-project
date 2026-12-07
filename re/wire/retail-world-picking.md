# Retail world picking and selected-object visibility

The witness is the Academy moss room, cell 0x860201B0. These are
behavioral observations from the retail client, installed DATs, and the
paired owner play-test. The stock ray scorer was also checked against the
installed executable. The full cell admission and retention paths still
need a targeted stock probe.

## Request, hover and active selection

- A UI item under the cursor supplies its own object ID. The world picker
  applies only to a point inside the current render viewport. The client
  subtracts the viewport origin and rejects coordinates outside the half-open
  width and height.
- A valid world point requests a selection pass. The request resets the
  previous found object and part. The completed pass publishes an object ID
  and part index through the SmartBox found-object notice. A miss publishes
  object ID zero.
- The found-object ID is separate from the active selection. Hover uses it
  for highlighting, tooltips and the cursor. The ordinary pick completion
  validates that the winning ID resolves to a weenie and rejects the
  PublicWeenieDesc UI-hidden bit (0x80). A rejected winner clears the found
  object and part. It does not fall back to another candidate or change
  active selection. A zero result likewise leaves active selection intact.
  Targeted use, drag and examining use distinct completion reasons.

Evidence anchors in the 2015 client: SmartBox::find_object (0x451CA0),
SmartBox::DrawNoBlit, Render::GetMouseSelectionObjectID (0x54D560),
UIElement_SmartBoxWrapper::RecvNotice_SmartBoxObjectFound (0x4E6760), and
ACCWeenieObject::SetUIHidden (0x58CB90). See also
[the cursor observation](../offsets/cursor-state.md#object-pick-completion-and-hover-identity).

## Part admission and ray scoring

- The renderer tests a part's drawing bound against the current viewcone.
  With portal subviews active, the part enters the scorer once after a
  subview admits it. A part also needs a pick-enabled current physics part.
  During normal drawing, a part enables picking when it belongs to a
  physics object with a nonzero ID. Anonymous draw-only scenery therefore
  does not become a pick result merely because its drawing triangles cross
  the ray. The UI-hidden flag is checked after the result is chosen.
- The cursor ray is transformed into the candidate part's frame. The
  candidate first tests its own GfxObj drawing sphere, taken from the
  root of its drawing BSP. A distance from that test may populate the
  sphere fallback. The sphere routine excludes rays starting inside or on
  the bound and directions with squared length below 0.0002. It uses the
  near root when positive and the other root otherwise; viewcone admission
  happens before this signed-distance calculation. The ordinary precise
  pick then walks the GfxObj drawing polygons in stored
  order and uses the first polygon hit for that part. A front-only polygon
  ignores a ray from its back side. A polygon hit must be at a nonnegative
  distance, within its edges, and have an absolute ray/normal dot product
  of at least 0.0002.
- The kept sphere and exact hits are separate. Each slot only replaces its
  existing result on a strictly nearer hit. A sphere farther than the
  existing exact result prunes that part. The final result prefers any
  exact hit over the sphere fallback. This is an object-part ray test
  over retail DAT data. The scorer does not launch a global collision
  trace through all scene meshes.
- Cell and portal admission can keep objects out of the scorer in the
  first place. The client paths that feed draw parts through ordinary
  walls, closed doors and portal subviews must be measured independently
  from part scoring and from physical line of sight. An occupied vision
  ray and a selection-ray miss are separate outcomes.

Evidence anchors: CPhysicsPart::Draw, RenderDeviceD3D::DrawMesh
(0x5A1970), Render's part scorer (0x54D350), CSphere::sphere_intersects_ray
(0x5384E0), and CPolygon::polygon_hits_ray (0x53A320).

## Retention and visibility

- Selecting a non-owned world object replaces the previous selection's
  range registration. The range is 75 metres if the player's own cell
  has a low word below 0x100, and 25 metres otherwise. Items owned by the
  player or held by the open ground container, current vendor or trade
  participant are excluded.
- The first check is due one second after registration and repeats every
  second while in range. It compares the horizontal distance between the
  player and target origins to the inclusive range. The horizontal path
  uses neither height nor collision radii.
- On range exit for the current selection, the client checks whether the
  selected object is in view. If it is, the range handler is registered
  again. Otherwise the active selection clears. This is evidence of a
  range-exit rule. It does not establish a generic per-frame LOS clear.
- The in-view flag is a latch. A find-object probe accepted inside the
  render viewport clears it. A successful draw of a part of the selected
  object sets it. The selected-object ID setter does not clear it, and the
  inventory-item shortcut bypasses the viewport probe. The wrapper can
  start a new probe for settled hover or pointer input. A camera turn or a
  frame without drawing does not by itself reset the latch.
- The Setup selection sphere, transformed and scaled with the object, is
  used for the selected object's onscreen bounds and offscreen indicator.
  This differs from the per-part drawing sphere used as a pick fallback.
- A miss, no-input camera movement within range, a range exit, an object
  removal, and an explicit clear are separate events. Replay these
  independently when examining the reported deselection.

Evidence anchors: CPlayerSystem::RecvNotice_SetSelectedItem,
CPlayerSystem::RegisterObjectRangeHandler (0x561040),
CPlayerSystem::CalculateObjectRangeChecks (0x5600D0),
ACCWeenieObject::ObjectsInRange (0x58CFD0), CPlayerSystem::OnObjectRangeExit,
  SmartBox::is_player_outside (0x451EC0), SmartBox::is_selected_object_in_view
  (0x451BF0), SmartBox::find_object (0x451CA0), CPhysicsPart::Draw, and
  SmartBox::GetObjectBoundingBox (0x452E60).

Stock range calibration with a generated character at Tufa retained a fresh
selection of the barkeep at 74.483 m. A fresh selection at 75.833 m cleared
about 1.1 seconds after dispatch with the natural camera facing away, while
the same distance with the held camera near the barkeep retained it. The
target stayed in every sampled world frame. Camera-only rotation after the
held take and a simulation-only walk from 72.317 to 78.743 m also retained
selection. Those takes did not observe the latch or force a viewport probe.

A follow-up sampled the client selection, draw ID, and visibility latch at
40 ms intervals. At 75.833 m the held camera first drew the barkeep and
set the latch. Turning the camera by 180 degrees and delivering synthetic
mouse moves through the hidden-stock transport left it set. An empty
viewport click at the away pose cleared the latch within one sample. The
active selection remained on the barkeep until a later sample 422 ms
after the latch cleared, consistent with the next scheduled range check.
The draw ID still named the barkeep when the active selection cleared.
At 74.483 m, repeated stationary probes toggled the latch while the
barkeep was being drawn. After turning away it stayed clear for the next
14.8 seconds, including the same empty clicks, and the barkeep remained
selected for the entire trace.

In the Academy, Jonathan stayed selected at 23.962 m and 25.385 m when the
player remained in the same connected indoor room. A simulation-only walk
from 22.910 to 25.142 m also retained him. In more distant rooms his IID
could be selected but was absent from the copied world frame. These takes
did not isolate an indoor range exit with the viewport latch cleared.

On a follow-up at 25.385 m, the camera drew Jonathan and stationary viewport
probes reset the latch between draws. Turning the held camera away let the
latch stay clear. Active selection cleared 47 ms after the last observed
reset, about four seconds before the first subsequent click. The later
click selected a different nearby object.

## Academy witness and physical geometry

The tree beside the saved player is the EnvCell static Setup 0x020002F2,
at landblock-local (23.022, -21.840, 0.005) metres. Its only part,
0x01000D22, has 54 drawing polygons and no physics polygons. The Setup
has no physics BSP, cylinders or spheres. At this spot the owner could
select Jonathan through or past the tree in stock. The paired native
Original View reported a pick block. The exact runtime hit and the
no-input retention case still need a controlled replay.

The common native query layer should read the resident DAT cell and world
placements already owned by the physics core. Cell BSP and directed
portals decide traversal. Physics BSP and polygon records, transformed
Setup cylinders and spheres, and terrain decide geometric intersections.
The source cell, hit location/fraction, and known object or placement
identity should be available to selection and to the separate camera
consumer. A missing cell is distinguishable from a clear query. Collision
membership for a moving character does not establish selection
eligibility. The caller owns the retail rules for the query it is making.
Unreal collision bodies, materials and rendered meshes are outside this
data path.

The current owner of resident cells and transformed collision placements
is AcCore's sphere-transition world. Use a read-only query over those
records on the thread that owns them, or over a coherent query snapshot.
Express the ray or segment relative to its starting cell's landblock and
keep its origin cell explicit. A hit is measured relative to the caller's
original segment even when traversal crosses a landblock or portal.
Distinguish the earliest eligible hit, a clear route, and unavailable
geometry. The caller supplies the object/placement eligibility and any
camera clearance policy. Selection scoring uses the separate retail part
pass above. Do not use the character mover to turn a blocked ray into a
slide or step.

The native physics query tests one resident cell at a time. Callers pass
the part of their original segment that lies in that cell, as two
fractions in [0, 1]. A caller crossing an aperture supplies the next
cell and advances the cursor fraction. Every hit keeps the segment's
original fraction, hit normal, and terrain, room, building, static or
dynamic identity. The query uses a line segment with no clearance.

The emulated picker captures the camera and admitted object parts from
the same completed frame. Static drawing-only room placements never add
a candidate. Part intersections use the original installed DAT drawing
data and the posed part transform. An ordinary world miss leaves the
selection unchanged.

Both frame providers publish the completion eligibility as the additive
v196 AC_OBJ_WORLD_PICK_REJECTED flag. The emulation reads that object
state from the same presentation frame as the admitted part. A flagged
part can still supply the winning hit. The rejection happens after the
scorer chooses its result and before publishing a hover or selection.

## Targeted stock checks

- Compare direct hits at an NPC silhouette edge, close misses, competing
  objects, self, a hidden object, and clicks outside the viewport. Log
  the two selection result slots and the final object/part result to
  distinguish admission, hit geometry, and precedence.
- Aim the same point past a draw-only tree, a physics-bearing placement,
  a wall and a door in both states. Measure the used occlusion geometry
  and portal restrictions rather than inferring them from draw order.
- Select Jonathan and check an empty world click, an occluded click, and
  camera motion with no click. Recheck beyond the indoor and outdoor
  ranges with the target in and out of view.
- Record paired native and stock controls in the Academy and across a
  normal door or cell boundary. Cover the shared query geometry with
  engine-free tests. Camera-arm behavior has its own test cases.
