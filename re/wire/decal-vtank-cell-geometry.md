# VTank cell and polygon boundary

The stock survey starts at the character roster, before entering the generated
Arwic character. A passive CLR call-boundary trace records fixed client entries
requested as delegates. Runtime type metadata identifies the installed VTank
delegate types; no plugin method bodies are read. The CLR boundary in this build
receives the entry in ECX and the delegate method table in EDX. Stack arguments
alone do not identify the requested entry.

## Observed geometry family

Addresses are RVAs at the retail image base. `receiver` is ECX for ThisCall;
other parameters below are stack arguments in order. The managed declarations
sometimes use a signed 32-bit integer for an address; it remains pointer-sized
on the x86 boundary.

| RVA | Client operation | Convention | Managed boundary |
| --- | --- | --- | --- |
| 0x10F490 | Physics radius | ThisCall | float(receiver) |
| 0x10F4B0 | Physics height | ThisCall | float(receiver) |
| 0x0526C0 | Frame global to local | ThisCall | void(receiver, vector output, vector input) |
| 0x133AF0 | Land cell lookup | Cdecl | pointer(cell id) |
| 0x133A80 | Point in outdoor cell | ThisCall | bool(receiver, vector) |
| 0x133A30 | Find terrain polygon | ThisCall | bool(receiver, vector, polygon-pointer output) |
| 0x12C4B0 | Cell water depth | ThisCall | float(receiver, vector) |
| 0x1AAC70 | Adjust position to outdoors | Cdecl | bool(cell id in/out, vector in/out) |
| 0x13A320 | Polygon/ray intersection | ThisCall | bool(receiver, ray, double output) |
| 0x139750 | Polygon/sphere intersection | ThisCall | bool(receiver, sphere, vector output) |
| 0x12E870 | Visible environment cell lookup | Cdecl | pointer(cell id) |
| 0x12CF10 | Point in environment cell | ThisCall | bool(receiver, vector) |
| 0x134640 | Sphere intersects cell structure | ThisCall | bool(receiver, sphere) |

The last three entries were constructed during a separate roster-to-interior
take in Arwic cell 0xC6A90147. The exterior and interior traces together request
all thirteen geometry operations. An exterior-only trace misses this branch.

The private skill query and automatic-attack abort are siblings also observed
in the same run: RVAs 0x193380 and 0x16BBD0. Their managed declarations are
ThisCall void(receiver, skill id, int output, raw flag) and ThisCall
void(receiver), respectively. Native skill lookup already substitutes an
authored callback. Abort support still needs its private lookup keys and
actual invocation checked.

The trace also includes seven non-VTank startup/appraisal entries. Their
function addresses are 0x108E60, 0x079AA0, 0x2A94A0, 0x07A200, 0x1088E0,
0x18F510 and 0x2A22A0. They must be assessed against the native adapter's
existing substitutions, rather than exposing every stock address blindly.

The managed vector prefix has three floats. Some declarations pass a value
type with one extra float; the frame routine leaves that trailing float
untouched. A sphere is center XYZ followed by radius. The ray metadata is
two consecutive three-float vectors. The frame and dimension contracts are in
[the geometry note](decal-vtank-geometry.md).

## Measured outdoor cell

For cell 0xC6A90009, two calls return one stable non-null pointer. ESP is
unchanged on return. Bounded data reads locate the cell id at offsets 0x28
and 0x58, quaternion at 0x5C, matrix at 0x6C and origin at 0x90. This cell's
frame is identity with origin (36,12,0). It is one measured outdoor cell;
this record does not define unobserved fields or interior cells.

## Client routine observations

Land-cell lookup delegates to the landscape's resident landblock lookup. A
missing block yields null; a present block indexes its outdoor cell array.
Point-in-cell is the success result of terrain-polygon selection. The cell's
pointer at 0x100 names an array of two polygon pointers. Selection tries them
in order with an XY-only polygon test, writing the first matching polygon's
address through the 32-bit output. A miss leaves that output untouched. The
XY test accepts edges and ignores point height.

The polygon's vertex-pointer array is at offset 0, vertex count is a byte at
0x0E, sides type is at 0x10, and its plane normal/distance occupy 0x20..0x2C.
Vertices begin with three consecutive position floats. The cell's water type
is at 0x50, pose at 0x54, and owning-landblock pointer at 0xF0.

Water depth has three cases. Dry is zero. Entirely water is 0.9. Partial water
uses the landblock's depth calculation when a block is present, otherwise 0.1.
For partial water, terrain type is bits 2..6 of each 16-bit corner word;
types 16..20 are water. Choose west on midpoint X equality and south on
midpoint Y equality. A water quadrant is 0.45 and a land quadrant is 0.1.
See [terrain water](transition-terrain.md) for classification and corner order.

Outdoor adjustment accepts low cell numbers 1..64, 0x100..0xFFFD and 0xFFFF.
It snaps X and Y to zero only when their absolute value is strictly less than
float32 0.0002. It computes global cell coordinates from the original block
and floor(point / 24), rejecting coordinates outside 0..2039. Success rewrites
the cell id and wraps X/Y into the new 192-metre block with double intermediate
arithmetic and one final float rounding. Failure clears the cell id. Z and
the vector's trailing field are not rewritten by that operation.

Ray intersection rejects a back-face direction only for a one-sided polygon.
A direction/plane dot magnitude below 0.0002 is parallel. The computed
intersection parameter must be nonnegative. Instruction observation confirms
the parameter is stored as double even when it is negative and the routine
then fails. A parallel or early back-face rejection leaves the output alone.
The point is evaluated from the double parameter; X and Y direction products
are rounded to float before adding the ray origin. Point-in-polygon accepts boundary points;
an edge's outward half-plane rejects only a negative signed result.

Sphere intersection reduces radius by 0.0002 and first rejects when the
absolute plane distance exceeds that reduced radius. Once that test passes,
it writes the projected center before checking polygon edges. It then checks
all edge half-planes, followed by edge/vertex proximity using the planar
circle remaining from the sphere/plane intersection. Both edge passes begin
with the closing edge, then visit vertices in array order. A negative inward
half-plane distance is outside. For an outside edge, reject if its squared
distance exceeds the squared inward-normal length times the circle's squared
radius; otherwise a projection onto the closed edge segment succeeds. A vertex
on or inside the circle also succeeds. An empty vertex list succeeds after
the plane test and projected-center write. The output's trailing float is not
part of this write. Inputs must be captured before writing an aliased output.

## Interior cell boundary

Visible-cell lookup searches the client's resident environment-cell table;
it returns null for an absent entry and does not load a DAT record on demand.
This differs from a general-purpose DAT lookup. Native compatibility must use
its session's available cell set and clear that availability at session reset.

### Resident cell table

VTank also walks that table directly, without a lookup call: it reads the
bucket-array pointer at VA 0x0081ED9C and the bucket count at 0x0081EDA4, then
follows each bucket's chain. A node holds the cell id at +0, the next node at
+4 and the cell at +8; 0x0081EDA8 holds the element count. A hidden stock run
inside a building at 0xC6A90147 found 191 buckets with every chain hashed by
id modulo 191, and 194 resident cells across four landblocks. In each block the
resident set equals the union of the block's building-entrance visible-cell
lists (LandBlockInfo), not every authored cell of the block.

The blocks are the square of radius 1 around the landscape load anchor:
the landblock of the player's last outdoor cell, which an indoor cell does
not move. The same run had a wider radius-3 landscape ring populated, but
its outer blocks contributed no resident cells. Native keeps that anchor from
the player's cell each frame; inside with no outdoor anchor yet (a direct
indoor login), it centers the square on the player's own landblock. An
interior outside the anchor's square can only be reached by teleport (a
detached dungeon), so native drops the anchor there and uses the same
own-landblock square until the player next stands outdoors; this fallback is
not yet stock-qualified.

Native publishes the same table from its available cell set, so the walk and
the visible-cell lookup agree: the nodes point at the records lookup returns.
The table is rebuilt before each frame's plugin callbacks when that set
changes, and withdrawn at session reset.

An environment cell has the common cell pose above, a cell-structure pointer
at 0x100 and a portals pointer at 0x10C. Its point test returns false when the
portals pointer is null. Otherwise it transforms the block-space point through
the cell frame, then tests it against the structure's cell BSP. A structure's
cell-BSP pointer is at 0x54; the BSP wrapper's first word is its root pointer.
The point and sphere routines read a node's plane at 0x14 and positive child
pointer at 0x30. These fields are projected as owned records; a native decoded
node pointer cannot substitute for a client-layout node pointer.
Point containment follows positive children and rejects a point whose plane
distance is less than -0.0002. The sphere test receives a sphere already in
structure-local coordinates, follows the same positive plane chain, and rejects
when a plane distance is at most -(radius + 0.01). Its managed declaration is
bool, so both partial and full intersection are success. Native's existing
decoded cell-BSP point and sphere predicates cover those boolean results.

The structure's room collision tree sits beside it: a second BSP wrapper
pointer at 0x50, again with the root at the wrapper's first word. VTank's room
initializer loads both trees and follows `[0x50]+0` to the root at once, so a
null wrapper fails containment before any test runs (#6451). The collision
tree's nodes use the layout in "BSP node kinds and polygon lists" below; its
polygon pointers resolve against the structure's own physics polygons, never
its drawing polygons. A stock read of cell 0xC6A90145 (environment 0x0D00033D,
structure 0) found 13 nodes, 6 split (`BPnN`) and 7 leaves, none solid, with 32
ordered polygon references, the first multi-polygon leaf listing 9, 17, 11,
16, 13 and 14 (private proof under `Y:\AC\Reports\6451`). During initialization
VTank also reads the root's first word as a table pointer and stores that
table's second word, which it never reads back; a null table word faults there
and clears the room. Native projects the tree whenever the structure
authors one, and leaves 0x50 null otherwise.

### Portal traversal records

The first live native interior take returned a non-null cell but then caught
a null reference in the plugin's cell-neighbor iterator. The candidate had
published the decoded eight-byte DAT portal entries directly. Those bytes are
not the runtime portal record: the client expands each to 24 bytes and resolves
its polygon pointer. This is a projection defect, not an ABI success.

Instruction observations at the client portal constructor/unpacker and cell
unpacker establish this runtime record:

| Offset | Field |
| --- | --- |
| 0x00 | Other cell id, or 0xFFFFFFFF for an outdoor portal |
| 0x04 | Other cell pointer, initially null |
| 0x08 | Resolved polygon pointer |
| 0x0C | Portal side: zero when DAT flag 2 is set, otherwise one |
| 0x10 | Sign-extended other portal id |
| 0x14 | Exact-match flag: DAT flag 1 |

A same-block other-cell number is expanded with the current block's high
16 bits. DAT flag 4 instead selects 0xFFFFFFFF. The stored polygon id is
matched against the ids of the cell structure's portal polygons; it is not
an index into that list. The structure has a portal count at 0x2C and polygon
pointer array at 0x30. Every resolved polygon uses the common polygon layout
and the same ray/sphere predicates as outdoor terrain.

The environment cell's portal count is at 0x108 and portal array at 0x10C.
Its common-cell fields at 0xE0/0xE4 contain the visible-cell count and an array
of full cell ids expanded from the DAT's low halves. Offset 0xE8 is the
can-see-outside bit, from DAT flag 1. Offset 0x104 holds an environment pointer;
it is not a portal count. Native must project the expanded records and their
owned polygons, rather than expose native DAT-reader object layouts.

### Environment ownership

The geometry-facing environment link also needs a compatible record, rather
than a null field or a pointer to the native DAT model. Client environment
lookup (RVA 0x131930) reads the structure-array pointer at 0x3C and selects
`index * 0x58`. The environment constructor/unpacker stores its array count
at 0x38. A structure's first word is its stored identifier; its portal array
and BSP fields above fit within the 0x58-byte stride.

Own the environment record, contiguous structure projections and their geometry
together. A cell's structure pointer must equal its environment's array entry,
and cells using the same environment/structure share that projection. A
non-contiguous decoded identifier set cannot supply this indexed boundary and
must remain unavailable. Keep the environment and geometry alive until reset;
receiver validity must account for any available cell sharing a structure.

The passive `vtank_cell_projection.js` probe records the cell and portal data
at the two plugin-originated client lookup boundaries, including changing
neighbor pointers, for stock/native comparison. It reads no plugin method bodies.

The rendered stock comparison in Arwic resolves that record difference: cell
0xC6A90147's three portals point to loaded cells 0xC6A90146, 0xC6A90148 and
0xC6A90155 through offset 0x04. The plugin then looks up those neighbors.
Cell 0xC6A90155 links back to 0xC6A90147 and has a second, outdoor portal
whose other-cell pointer stays null. Expanded DAT records with null neighbor
fields do not satisfy this live boundary.

Publish the complete available interior-cell graph before returning a visible
cell: build stable owned records for the seed cells and their visibility lists,
register their geometry receivers, then resolve portal links among those
records. This two-phase construction handles back-links and self-links without
recursive loading. Unavailable neighbors and outdoor portals remain null. When
the seed set changes, refresh the links and clear links from unavailable cells;
do not turn every disk record into a resident cell.

### Interior static objects

The installed client's `CEnvCell` allocator reserves 0x148 bytes. The earlier
native cell projection stopped at 0x110, where the containing native object's
decoded cell began. A consumer reading the retail tail therefore saw native
DAT metadata in place of runtime fields. The environment's data id is stored
at 0x28 of its 0x40-byte allocation.

| Cell offset | Runtime field |
| --- | --- |
| 0x110 | Static placement count |
| 0x114 | Contiguous uint32 model ids |
| 0x118 | Contiguous 0x40-byte frames |
| 0x11C | Contiguous pointers to realized static physics objects |

In the matched hidden-simulation Arwic trace, cell 0xC6A90145 has ten static
entries and 0xC6A90147 has eight. Both model lists preserve the decoded DAT
order, including duplicate model ids. Each sampled frame preserves the DAT's
origin and quaternion and supplies the cached rotation matrix. Each realized
physics object has object id zero and the containing cell's id. The stock
static slots include both Setup models and a direct GfxObj model.

Native owns the full cell record, the parallel lists and the projected physics
objects together. An empty placement list has count zero and null pointers.
The lists preserve placement order and the same slots throughout the session,
and are invalidated with the cell on reset. Valid Setup models project their
authored cylinder and sphere arrays through the static physics object's part
array. A direct GfxObj has a transient setup with zero primitive counts. If a
model cannot resolve, its model and frame remain available and the realized
object slot is null. Static objects have no network instance id. The remaining
differences include the live object lists and landblock link.

The paired comparison used the original entry cell 0xC6A90147 and a fresh
Drudge in 0xC6A90145. Cell ids, the indexed environment-to-structure link,
all 17 visible ids and all five portal destination ids match for 0xC6A90145.
The trace establishes the tail mismatch independently of the caught VTank
exception.

### Owning landblock

The cell's pointer at 0xF0 names its owning runtime landblock. Both sampled
Arwic interiors, 0xC6A90145 and 0xC6A90147, point to the same record with
data id 0xC6A9FFFF at 0x28. The installed landblock allocator reserves 0x130
bytes. Native must keep one owned 0x130-byte landblock projection per valid
loaded DAT landblock, with the data id in that field. Outdoor and interior
cell projections of the same block share its address until session reset.
An available interior can still be returned when the terrain record cannot
be decoded, in which case its owning-landblock link is null. The native
terrain record remains a separate input to terrain and water queries.

The landblock's 0x104 count and 0x108 pointer are the runtime static-object
list maintained by the landblock's insert and destroy routines. This list
also includes generated scene objects, so a DAT placement count cannot stand
in for it. The cell's 0x9C count and 0xA0 pointer likewise describe the live
positioned-object list. Its stock entries include both anonymous static
objects and changing dynamic objects. That list requires runtime membership
and object lifetime tracking.

### Outdoor collision candidates

An outdoor stock geometry take in Arwic cell 0xC6A90009 measured a second
count and pointer pair at 0xC4 and 0xC8. The pointer addresses a contiguous
array of shadow-object pointers. The positioned-object list at 0x9C and 0xA0
instead contains physics-object pointers. A shadow record has the underlying
object's id at 0x08, a physics-object link at 0x0C and an owning-cell link at
0x14. The stock insert and remove routines maintain the owner link. The stock
collision iterator follows the physics-object link. The sampled outdoor cell
contained the target in both arrays. Membership and order can change as
objects move. The measured cell provides no cross-cell overlap rule.

On each outdoor lookup, publish the current unparented physics objects whose
accepted positions name that cell. Each shadow links to the same live physics
object as its positioned-array entry. Preserve the shadow record's address
while the object remains in the cell, and retain the physics owner until the
cell refresh drops that entry. Empty arrays have zero counts and null pointers.
Reset drops the cell and its membership. This projection covers live objects
with positions in the cell. Adjacent-cell overlaps and anonymous static-list
membership need separate observations.

The same cell's pointer at 0xF8 addressed an anonymous physics object with
its position in 0xC6A90009. This object has a distinct virtual table from the
anonymous entries in the positioned-object array. The geometry consumer
checks the pointer before the sample collision routine and before an
auxiliary enumeration. The sampled target was a distinct dynamic entry in
both object arrays.

### Outdoor building object

The stock 0xF8 objects in Arwic cells 0xC6A90001, 0xC6A90009 and 0xC6A90011
match the authored building placements in landblock record 0xC6A9FFFE. The
objects have id zero, the containing outdoor cell id, the authored origin
and quaternion, and unit scale. An outdoor cell without a matching
placement returned a null pointer. Use the outdoor cell containing the
authored origin, with the same block-local 24-metre cell assignment used
for native movement's building collision.

For the observed direct GfxObj placements, the part array has state
0x00010000, unit scale, and a transient setup with id zero and no collision
spheres or cylinders. The part count at 0x58 is one and the pointer at 0x5C
addresses that part. Its GfxObj array at part offset 0x20 supplies the
authored model id at GfxObj offset 0x28. Model and placement records supply
the backing data. Keep the building object, setup and part pointers alive
with the outdoor cell until session reset.

The selected graphics model has a physics BSP pointer at 0x78. The stock
collision routine uses the pointer as a BSP tree, and the tree's first word
points to its root node. All three sampled Arwic models supply a resident
tree. The attack geometry predicate checks the tree pointer before reading
the part's scale and frame.

Project the decoded DAT physics tree with the same root-pointer representation
as the interior cell BSP. The stock node unpack and destruction routines use
independent child pointers at 0x30 for the positive child and 0x34 for the
negative child. Preserve both authored branches and use null for absent
children. A model without an authored physics tree has a null tree link.
The model cache owns the projected tree until session reset.

### BSP node kinds and polygon lists

VTank's collision traversal also reads each node's kind, its polygon list
and, on a leaf, the solid flag. A passive stock read of the Arwic building
model 0x01002D1B (cell 0xC6A90001) found 335 nodes: 167 split nodes and 168
leaves, 178 polygon references and 94 solid leaves. One solid leaf listed
polygons 66, 72, 110 and 116 in authored order. Private proof is retained
under `Y:\AC\Reports\7023`.

| Byte offset | Type | Field |
| --- | --- | --- |
| `0x24` | uint32 | Kind: the authored four-character tag, most significant byte first (`LEAF` = `0x4C454146`) |
| `0x28` | uint32 | Polygon count |
| `0x2C` | pointer | Array of polygon record pointers, in authored order |
| `0x38` | int32 | Leaf index (leaf only) |
| `0x3C` | uint32 | Solid flag (leaf only) |

Each polygon pointer addresses the polygon record described above, whose id
is at 0x0C, from the same model's physics polygons. A cell structure's cell
tree (the structure's `0x54` BSP) authors no polygon lists and no leaves, only
split nodes with their kind, plane and children, so its nodes always read an
empty list. Native owns the records and the pointer arrays with the tree. An empty list has
count zero and a null array. A listed id with no authored polygon (not seen in
retail data) is left out, so the count is always the number of valid pointers. Native projects every node with the 0x40-byte
leaf layout; a split node's leaf fields are zero. A node's first word points
to one host-owned, read-only table of two zero words shared by every projected
node in every tree: it satisfies the room initializer's read and offers nothing
callable. The bytes between it and the plane (0x04-0x13, the bounding sphere)
are not yet qualified and stay zero.

### Building entrances

VTank's combat geometry traversal follows the building object's entrance
list, which sits just past the base physics record: a count at 0x178 and, at
0x17C, an array of pointers to entrance records. A stock read of the Arwic
building in cell 0xC6A90001 (model 0x01002D1B, origin 12, 12, 42) found four
pointers in exactly the authored order of the placement's entrances in
0xC6A9FFFE. The buildings in 0xC6A90009, 0xC6A90011 and 0xC6A90019 had count
zero. Private proof is retained under `Y:\AC\Reports\7011`.

| Byte offset | Type | Field |
| --- | --- | --- |
| `0x00` | uint32 | Side: 0 when authored flag bit 0x2 is set, else 1 |
| `0x04` | uint32 | Destination cell id: the authored cell number with the landblock's high word |
| `0x08` | int32 | Authored other-portal index |
| `0x0C` | uint32 | Exact match: authored flag bit 0x1 |
| `0x10` | uint32 | Visible cell count |
| `0x14` | pointer | Owned array of visible cell ids, each with the landblock's high word |

The stock record is 0x1C bytes; 0x18 is not yet qualified and native leaves
it zero. The measured entrances had flags 0x0003, 0x0003, 0x0003, 0x0001,
sides 0, 0, 0, 1, indices 0, 1, 3, 2, all destination 0xC6A901AE, and one
visible cell each, 0xC6A901AE. Unlike an interior cell portal, a building
entrance always takes the landblock's high word; there is no outdoor
sentinel for flag bit 0x4.

Native owns the records, their visible-cell arrays and the pointer array
with the building object, so they share its lifetime. A building without
entrances has count zero and a null array. Drawing the building and its
model collision still use the authored model geometry above.

## Native ownership and availability

Use the existing DAT readers, terrain-triangle construction and cell-BSP
predicates. Cell and polygon projections must have stable addresses during a
session. Build the outdoor pair from the real height table and landblock;
do not synthesize a flat pair when a record is unavailable. Seed interior
availability from positioned session objects and their decoded visible-cell
lists, plus the building-entrance visible cells of the loaded landblock
square, rather
than exposing arbitrary disk cells as resident. A missing or
invalid record returns null, and a foreign or released receiver fails without
dereferencing it. Clear cell availability and receiver registrations on logoff.

The compatibility entry list is shared by guarded-page preparation and exact
execution redirection. Every listed page remains anonymous data and NX: CLR
may inspect the entry byte, but execution redirects only at the eleven fixed
geometry entries above (radius/height use the private authored callbacks).
Other addresses in the reserved retail range retain the existing fault audit.

Native's own physics residency is wider than stock's measured set: it keeps
every authored cell of the 3x3 landblocks around the player's block. The
projection does not copy it. Where stock is measured (a landblock with
buildings), the stock rule above stands, and the Arwic interior matched it
194/194. In a detached dungeon (inside, no outdoor anchor, and a landblock with
no buildings), no building entrance names the cells, so the projection also
admits every authored cell of the player's landblock (its LandBlockInfo cell
count), as native physics does (#7192). Stock's resident set in a dungeon is
not yet measured.

The native implementation must use decoded terrain/environment geometry and
owned stable projections. It must preserve output-on-failure behavior where
the client writes an output before its final result. Missing cell data cannot
be replaced with fabricated flat terrain. The current native candidate
implements this cell/polygon family. Outdoor lookups and terrain selection
work in the live plugin, and the interior neighbor links now match stock.
VTank still catches an interior geometry-system error before further traversal;
the host remains alive. The caught iterator path remains follow-up work.
