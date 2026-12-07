# Landscape scenery collision

Retail generates scenery from the landscape DAT records as each landblock
becomes resident (VA 0x5311A0). This is separate from the authored stabs in
the block info and from server objects. All coordinates below are in metres
in the landblock frame. The core reads the same inputs from the installed
DATs, and collision uses the ordinary resident object path.

## DAT records

RegionDesc v3 (VA 0x4FFEC0) supplies the scenery lookup after its height
table. The prefix is the u32 record id, region number and version, the
region name, eight 32-bit land definitions and 256 float32 heights. A
packed string is a u16 byte length, an extended u32 length when the u16
is 0xFFFF, the bytes, and padding to four bytes. The sections after the
heights are ordered as follows.

| Section | Wire layout |
| --- | --- |
| GameTime (VA 0x5A7FD0) | 20 bytes of scalar fields, packed year spec, counted day periods (8 bytes and a packed name each), counted packed weekdays, counted seasons (4 bytes and a packed name each) |
| Parts mask | u32 |
| SkyDesc (bit 0x10, VA 0x502820) | Two doubles and counted day groups. Each group has a float32 chance, packed name, counted 36-byte sky objects, and counted lighting periods. Each lighting period has 44 scalar bytes and counted 24-byte object replacements. All numeric arrays remain aligned to four bytes. |
| SoundDesc (bit 0x01) | Counted tables. Each table has a u32 sound-table id and counted 20-byte sound rows. |
| SceneDesc (bit 0x02) | Counted scene types. Each has a u32 ambient table index, then a count and u32 scene ids. |
| TerrainDesc | Counted terrain types. Each has a packed name, u32 colour, then a count and u32 scene-type indices. Index 0xFFFFFFFF means no scene type. |

Counts above are u32. The collision reader stops after the terrain types.
A RegionDesc without SceneDesc generates no scenery. Missing or invalid
scene records supply no entries. The height-table reader still accepts
its existing prefix.

The Scene record (type 0x12, VA 0x5A7410) has a u32 id, a u32 count, and
then 76 bytes per ObjectDesc in list order (VA 0x5A7220).

| Offset | Type | Field |
| --- | --- | --- |
| 0 | u32 | GfxObj or Setup id |
| 4 | 7 x float32 | Base origin XYZ and quaternion WXYZ |
| 32 | float32 | Frequency |
| 36 | 2 x float32 | X and Y displacement ranges |
| 44 | 2 x float32 | Minimum and maximum scale |
| 52 | float32 | Maximum heading rotation in degrees |
| 56 | 2 x float32 | Minimum and maximum terrain normal Z |
| 64 | u32 | Align to slope |
| 68 | u32 | Orient flag (unused here) |
| 72 | u32 | Server weenie id (nonzero entries are not placed by the landscape) |

## Generate one block

Visit the 9 by 9 terrain vertices X-major, then each chosen scene's
entries in their saved order. Global vertex X and Y are the respective
landblock byte times eight plus the vertex index, including the far
edge. Terrain bits 2 through 6 select a terrain type and bits 11 through
15 select its scene-type slot (VAs 0x4FF3E0, 0x4FF3F0 and 0x4FF570).
Choose from the slot's scene ids with the integer hash
`(X * 0x2A7F2B89 + 0x6C1AC587) * Y - X * 0x421BE3BD + 0x7F8CDA01`.
Hash arithmetic wraps modulo 2^32. Convert an unsigned hash to a draw
by multiplying by exactly 2^-32. The index is floor(draw times scene
count), with zero used for a single scene or an index outside the list.

For object draws use `Y * 0x6C1AC587 - X * 0x421BE3BD -
(X * Y * 0x5111BFEF + 0x70892FB7) * salt` with the same unsigned
arithmetic. The entry's zero-based index is added to each salt except
the quarter turn. Keep the entry when its draw at salt 0x5B67 is strictly
less than the frequency and its server weenie id is zero.

- Placement (VA 0x5A6CC0) begins at the base origin. Positive displacement
  ranges add a draw times their range, at salts 0xB2CD and 0x11C0F.
  Round each displaced coordinate to float32. The vertex-only draw
  at salt 0xE7EB selects one of four equal bins. Rotate the offset
  as (x,y), (-y,x), (-x,-y) or (y,-x), respectively. Add the vertex
  position (its local indices times 24). Accept origins in [0,192) on
  each axis. The containing cell is `1 + 8 * floor(x / 24) + floor(y / 24)`.
- Skip a cell with a building. Skip roads (VA 0x530D30) using the four
  terrain corners' low two bits, where any set bit marks a road corner.
  A single corner uses a strict five-metre Manhattan distance. An edge
  pair uses a strict five-metre strip along that edge. Diagonal pairs use
  abs(x-y) < 5 for SW/NE or abs(x+y-24) < 5 for NW/SE, in local cell
  coordinates. Three corners use the union of their marked edges. Four
  corners exclude the entire cell.
- Intersect the selected cell's two terrain triangles in their usual
  order (VA 0x533A30). Keep an ordered normal Z in the inclusive
  [minSlope,maxSlope] range (VA 0x52FDD0). Set the origin's Z to the
  plane height before creating the object (VA 0x52FD90).
- The object's orientation starts at the base quaternion. An aligned
  entry takes the heading of the reversed terrain normal (VA 0x5A6F60).
  Otherwise a positive maximum rotation takes a draw times that maximum
  at salt 0xF697 (VA 0x5A6E60). Both operations replace heading using
  the base forward vector's Z and a unit horizontal vector at the new
  heading (VA 0x536B80). A near-zero horizontal normal takes heading zero.
- Equal scale limits use that value. Otherwise the uniform scale is
  `min * pow(max / min, draw)` with salt 0x7F51 (VA 0x52FE00). The retail
  divide is wider than float32 and the final scale is stored as float32.

## Collision and order

Retail registers buildings first, then the authored outdoor stabs, then
the generated scenery for the block (VAs 0x531780 and 0x5311A0). A generated
entry goes through the same part-array initialization as a stab. A physics
BSP selects the resolved part geometry. Otherwise use Setup cylinders,
or its spheres when there are no cylinders. Entries with no collision
shape contribute no blocker. See [resident object collision](resident-object-collision.md).

Retail tests the generated object at unit scale before adding it to its
home cell (VA 0x511B00). Test every cylinder's transformed low point and
radius when there is no BSP. A BSP or a sphere-only Setup uses the
transformed sorting sphere. For a bare GfxObj with a physics BSP, the
simple one-part Setup takes this sphere from the BSP root (VA 0x520BB0).
An object without a shape tests its origin
with radius zero. The centre must be at least the radius on each lower
edge, and strictly below 192 minus radius on each upper edge (VA 0x50F2D0).
Register its static cell shadows at unit scale, using cylinder shadows
when present and part bounds otherwise (VA 0x515C60). The following scale call
changes the part array and narrow-phase shape without reordering its
cell shadows (VA 0x512680).

At the outdoor replay split, the scene chosen on block 0x0602 at vertex
(6,7) is 0x120002BC. Its first entry creates Setup 0x020012FD near
(139.457,160.72156,23.393463) at scale 1.0518113. The cylinder deflects
the player at frame 22445. With the same preceding pose and intended
step, adding that cylinder reproduces the recorded position exactly.
