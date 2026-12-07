# Physics records in the DATs

The core reads the installed cell and portal DATs directly. The layouts below follow
the clean-room datpipe reader in `datpipe/Dat/`. All numbers are little-endian.
Offsets in the DAT container are file offsets. The retail VAs refer to the 2015 build.

## Container

`CLBlockAllocator::OpenDataFile` (VA `0x675920`) reads the magic `0x5442`,
block size and B-tree root at file offsets `0x140`, `0x144` and `0x160`.
`CLBlockAllocator::Load_Data` (VA `0x675480`) follows blocks by the next-offset
u32 at their start. Zero ends the chain, and bit 31 marks a free block. The rest
of each block is payload.

`BTree::Search` (VA `0x674160`) reads nodes of 1,716 bytes from those chains.
A node is 62 child offsets, one u32 entry count (maximum 61), and space for
61 entries. A zero first child identifies a leaf. Each entry contains six
u32s in order: flags, object id, block offset, stored size, date, and
iteration. Flags bit 0 selects compression, and the upper half is the version.
A compressed record begins with its u32 uncompressed size followed by a zlib
stream (`DiskController::Decompress`, VA `0x671A20`).

## Collision geometry and shapes

| Record | Retail routine | Layout and fields retained |
|---|---|---|
| GfxObj, portal `0x01` | `CGfxObj::Serialize` (`0x5356B0`) | After id, flags and the surface list, read the vertex array. Bit 0 adds the physics polygon list and physics BSP. Skip the sort center, drawing data (bit 1), and degrade id (bit 3). |
| Environment, portal `0x0D` | `CEnvironment::UnPack` (`0x531A30`) | Id, u32 shape count and inline CellStruct records keyed by shape id. |
| CellStruct, inline | `CCellStruct::UnPack` (`0x534A40`) | Shape id and u32 counts for drawing polygons, physics polygons and portals. Then vertices, drawing polygons, u16 portal polygon ids and four-byte alignment, cell BSP, physics polygons and physics BSP. A flag u32 selects an optional drawing BSP. Align to four bytes after the shape. |
| Setup, portal `0x02` | `CSetup::Pack` (`0x5210A0`) | Id, flags, part ids, optional parents and scales (bits 0 and 1), holding locations, connections and placements. Then the counted cylinders and spheres, followed by height, radius, step-up and step-down heights. Bit 3 selects part BSP collision. Sorting and selection spheres, lights and default ids end the record. |

Vertices are keyed by u16 id. The reader retains their origins and skips normals
and texture coordinates. Polygons keep their ordered signed vertex indices and
surface indices. Type 1 repeats the positive surface on the negative face.
The GfxObj surface and polygon counts use a packed integer. The leading
byte carries seven bits if bit 7 is clear. Otherwise read a second byte
and use the low 15 bits, or if bit 6 of the first byte is also set, use
the low 14 bits and append another little-endian u16.

`BSPTREE::UnPack` (VA `0x53A590`) reads each four-character node tag as a
u32. Internal nodes carry a splitting plane (normal xyz and distance).
The table gives the children that follow it, positive before negative.

| Tag | Children |
|---|---|
| `PORT`, `BPnN`, `BPIN` | Positive and negative |
| `BPnn`, `BPIn` | Positive |
| `BpIN` | Negative |
| `BpIn`, `BPOL`, `BPFL` | None |

Physics internal nodes except `PORT` carry a bounding sphere after the children.
A physics `LEAF` carries its index, solid flag, sphere and u32-counted u16
polygon ids. Cell BSP nodes carry no sphere and the cell DAT shapes use
terminal planes rather than `LEAF` records. Drawing BSP data is read past,
while the cell's drawing polygons are retained for portal geometry.

## Cell placement and terrain

`CEnvCell::UnPack` (VA `0x52E0D0`) starts with the id, flags, repeated id,
two u8 counts (surfaces and portals) and a u16 visible-cell count. After the
u16 surface slots come the u16 environment suffix, u16 shape key and frame
(origin xyz then quaternion wxyz). Each portal is four u16s in order: flags,
polygon id, other cell low half and other portal index. The last value is signed.
Portal flags bit 2 marks an outdoor portal. The visible cell low halves follow.
Cell flags bit 1 adds a u32-counted list of static object ids and frames, and
bit 3 adds a restriction object id. The high half of a local cell reference
comes from the containing landblock.

`CLandBlock::UnPack` (VA `0x530050`) reads a cell DAT record whose id ends
in `FFFF`: id, has-objects u32, 81 u16 terrain words, 81 u8 height indices,
and padding to four bytes. Both grids are column-major, indexed by
`9 * x + y`. The indices select floats in the version-3 Region record
(`CRegionDesc::UnPack`, VA `0x4FFEC0`). The region starts with its id,
region number, version, a padded length-prefixed string and 32 bytes of
legacy land definitions. The next 256 f32s are its height table.
