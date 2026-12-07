# Retail terrain water and edge transitions

This extends the [dry terrain transition](sphere-transition.md) with
shoreline support, steep and missing support, and optional edge avoidance.

## Water classification and contact

Each retail terrain word supplies the terrain type in bits 2 through 6.
The 2015 classification table at VA `0x7C9EC0` marks types 16 through 20
as water and all other types as land. `CLandBlockStruct::CalcCellWater`
(VA `0x532290`) reads the four corners at `9*x + y` with X and Y each
spanning the cell's two grid coordinates. `CalcWater` (VA `0x533520`)
sets both the individual cell and its owning landblock classification.

| Class | Cell corners | Landblock cells | Contact depth |
|---|---|---|---|
| Dry | Zero water corners | All dry | 0 m |
| Partial | One to three water corners | A mixture of wet and dry area | 0.45 m in the quadrant at a water corner, 0.1 m in a land corner |
| Entirely water | All four corners are water | All entirely water | 0.9 m |

`CLandBlockStruct::calc_water_depth` (VA `0x532330`) tests the low
point's XY against the cell midpoint. Use west on X equality and
south on Y equality. Indices within a partial cell are SW, NW, SE, NE
at offsets 0, 1, 9 and 10. `CObjCell::get_water_depth` (VA `0x52C4B0`)
uses 0.1 m for a partial cell with no owning landblock.

`CLandCell::find_env_collisions` (VA `0x533C60`) first looks up the
ordinary terrain polygon. Once there is a polygon, a whole
**landblock** classified as entirely water rejects an ordinary mover
unless physics-object state bit `0x40` permits it. A fully wet cell in
a partly wet landblock proceeds normally.

`OBJECTINFO::validate_walkable` (VA `0x50DAE0`) adds the water depth to
the ordinary signed distance from the sphere's low point to the
selected terrain plane. The normal, cell id and stored plane are still
the original terrain outputs. Partial and entirely wet cells both
set the contact's water flag. The step retry's lift and remaining
fraction use the depth-adjusted gap. The initial penetration lift in
`CTransition::adjust_offset` skips contacts carrying the water flag
(VA `0x50AE40`).

## Failed standalone step and cliff response

The ordinary physics-object transition copies physics-state bit `0x00400000`
into object-info bit `0x0200` (installed-client entry VA `0x512790`, flag
test at `0x51279C`). The mapping runs before contact flags are initialized.
It does not branch on the movement command or gait. A later insert uses
the saved walkable contact to decide whether the edge response applies.
An airborne jump can still cross the edge with this physics bit set.

`CTransition::transitional_insert` invokes `CTransition::edge_slide`
(VA `0x50BEA0`) after the standalone step-down attempts fail. The
failed-step policy runs only for a previously grounded transition
with supported stepping and an active check cell. The two-sphere
half-depth rule runs before this policy.

A standalone downward probe with a valid walkable contact can still
fail the edge check before placement clearance when bit `0x200` is
set. `CTransition::check_walkable` (VA `0x50BAC0`) accepts a path with no
cached face. With a cached face, halve its stored sphere radius and
test the projected disk on that face (`0x50CEB0`, `0x539BA0`). If that
fails, save and lower the check position once using the ordinary
depth bound, including the half-depth cap for a two-sphere body.
Run one support-only insert and restore the saved check position.
On that pass a terrain penetration or a supported BSP face stops
the scan. A BSP face passes only if the original sphere overlaps it
and the projected half-radius disk still reaches it (VA `0x53AC30`).
The test accepts if the insert returns a non-OK state.

If the previous contact was not walkable, or object-info bit
`0x200` is clear, restore the saved check frame, clear contact and
accept it. With the bit set on a previously walkable mover:

1. If the failed probe recorded a plane below the walkable Z
   allowance, restore the saved check position, use the bad plane
   for a cliff slide, then clear contact and retry.
2. If the probe stored a walkable BSP face, restore the check
   position and clear contact. Use the face's crossed-edge test
   and slide along a crossed edge, or collide when there is none.
3. With neither plane nor face, probe again at the current committed
   centre, then restore the original check position and clear
   contact. An old walkable face can supply its edge test. No
   recovered face returns Collided.
4. A remaining valid plane with no usable face restores the saved
   position, clears contact and accepts.

For `CTransition::cliff_slide` (VA `0x50B1A0`), cross the bad normal
with the last contact normal, then take the cross product of the
global up vector and that intersection direction. Normalize the
result as the slide normal. A length below `0.0002f` returns OK.
Take the dot product of the candidate primary displacement and the
normal. Add the normal times the negative absolute dot product to
the saved check frame. If the dot was originally positive, negate
the recorded collision normal. This adjusted result re-enters the
insert loop.

For the BSP precipice case, keep the last walkable face, its local
up and the candidate sphere in its frame.
`SPHEREPATH::precipice_slide` (VA `0x50D750`) requests a crossed
edge from the face (VA `0x53A040`). It rotates the returned normal
to the common landblock frame and flips it if it points along the
candidate displacement. The ordinary sphere slide consumes that
normal.

The crossed-edge test requires an absolute face-normal dot local-up
of at least `0.0002f`. Project the sphere centre onto the face by
moving along local up. For each ordered edge, including the closing
edge first, take the cross product of the face normal and the
directed edge. A strictly negative dot with the projected point's
offset from the edge's first vertex crosses that edge. Return the
first such normal at unit length. Points on the line do not cross.
