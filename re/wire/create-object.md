# 0xF745 CreateObject

`CM_Physics::DispatchSB_CreateObject` (VA `0x6AD830`) passes the three descriptions
to `SmartBox::HandleCreateObject` (VA `0x454D20`).

| Offset | Type | Field |
|---:|---|---|
| 0 | u32 | message type, 0xF745 |
| 4 | u32 | object id |
| 8 | ObjDesc | appearance |
| variable | PhysicsDesc | physics state and placement |
| variable | PublicWeenieDesc | public object properties |

The dispatcher reads the id without checking its size and ignores the results of
all three unpackers. It passes each the remaining message size at that block's
start. The core checks every read against the bytes remaining at that read,
rejects a failed block or wrong type, and resets the output on failure. Bytes
after the final alignment are ignored.

## Alignment and compressed IDs

All values are little-endian. Scalars can start at odd offsets. Where a table
says align, consume 0-3 bytes to the next four-byte boundary measured from the
message start. The core requires these bytes and accepts any padding values.
Retail aligns its buffer pointer (the message starts aligned). ObjDesc and
PhysicsDesc zero-fill padding in place, as does `PackObj::ALIGN_PTR` (VA
`0x4FD1B0`) at the PublicWeenieDesc boundaries. The string unpacker just advances.
These retail alignment operations use signed pointer remainder and can add an
extra word on an unaligned pointer with its high bit set. The core uses the
message offset, independent of the caller's buffer address, and leaves input
bytes intact.

`Unpack_AsDataIDOfKnownType` (VA `0x6854F0`) reads a u16 head. If bit 15 is
clear, the head is the delta. Otherwise a u16 tail follows and the delta is
`((head & 0x3fff) << 16) | tail`. Bit 14 of the long head is ignored. Add the
base for the resource type to recover the id. `Unpack_AsWClassIDCompressed`
(VA `0x6855A0`) uses the same marker, takes all 15 low bits of the long head
(`0x7fff`), and adds no base. Both retail helpers read without a size check.

## ObjDesc

`ObjDesc::UnPack` (VA `0x5ACDA0`).

| Order | Type | Field |
|---:|---|---|
| 1 | u8 | marker, must be 0x11 |
| 2 | u8 | subpalette count |
| 3 | u8 | texture change count |
| 4 | u8 | animation part change count |
| 5 | compressed ID, base 0x04000000 | base palette, only if subpalette count is nonzero |
| 6 | subpalette x subpalette count | palette changes |
| 7 | texture change x texture change count | texture changes |
| 8 | animation part change x animation part change count | part changes |
| 9 | align | end of ObjDesc |

| Entry (retail UnPack VA) | Fields in wire order |
|---|---|
| Subpalette (`0x5AEB60`) | compressed ID (base 0x04000000), u8 offset, u8 color count |
| TextureMapChange (`0x5AE9D0`) | u8 part index, compressed old ID and compressed new ID (both base 0x05000000) |
| AnimPartChange (`0x5AEAC0`) | u8 part index, compressed ID (base 0x01000000) |

Subpalette offsets and lengths are in units of eight. A zero count encodes
256 units (2048 after scaling). The entries have no individual padding.
Retail checks each entry's minimum size (4, 5, and 3 bytes respectively) but
the compressed ID reader can consume extra words unchecked. Subpalette also
checks that two bytes remain after its ID. The marker, counts, base palette
and final padding have no ObjDesc size check. A bad marker advances by one
byte before ObjDesc returns failure.

Retail maintains ordered lists. Adding a subpalette (`0x5ACA20`) discards the
incoming entry if an existing full palette (offset 0, scaled length 2048)
supersedes it (`0x5AE920`). Otherwise it removes earlier entries with the same
offset and length, or all earlier entries when the incoming one is full
(`0x5AC6F0`, `0x5AE8E0`), then appends the entry. This compares ranges, not IDs,
and partially overlapping ranges coexist. Texture changes replace the earlier
entry with the same part index and old texture id (`0x5AC760`, `0x5AEA30`).
Animation part changes replace the earlier entry for that part index
(`0x5AC7D0`). Replacements append at the end. The core retains the effective
lists and the complete wire lists.

## PhysicsDesc

`PhysicsDesc::UnPack` (VA `0x51E8E0`). In the presence column, a mask means
that bit must be set in Flags.

| Order | Type | Presence | Field |
|---:|---|---|---|
| 1 | u32 | always | Flags |
| 2 | u32 | always | physics state |
| 3 | u32 | 0x10000 | movement byte count |
| 4 | bytes | 0x10000, count > 0 | [MovementData](motion-messages.md#movementdata), bounded by the count |
| 5 | u32 | 0x10000, count > 0 | autonomous movement |
| 6 | u32 | 0x20000 and 0x10000 clear | animation frame id |
| 7 | Position | 0x8000 | cell and frame below |
| 8 | u32 | 0x2 | motion table id |
| 9 | u32 | 0x800 | sound table id |
| 10 | u32 | 0x1000 | physics script table id |
| 11 | u32 | 0x1 | setup id |
| 12 | 2 x u32 | 0x20 | parent object id, parent attachment location |
| 13 | u32 + count x (2 x u32) | 0x40 | child count, then object id and attachment location per child |
| 14 | f32 | 0x80 | scale |
| 15 | f32 | 0x100 | friction |
| 16 | f32 | 0x200 | elasticity |
| 17 | f32 | 0x40000 | translucency |
| 18 | 3 x f32 | 0x4 | velocity x, y, z |
| 19 | 3 x f32 | 0x8 | acceleration x, y, z |
| 20 | 3 x f32 | 0x10 | omega x, y, z |
| 21 | u32 | 0x2000 | default script |
| 22 | f32 | 0x4000 | default script intensity |
| 23 | 9 x u16 | always | position, movement, state, vector, teleport, server-controlled move, force position, object description, instance timestamps |
| 24 | align | always | end of PhysicsDesc |

`Position::UnPack` (VA `0x5AA740`) reads a u32 cell id, then
`Frame::UnPack` (VA `0x535EE0`) reads seven f32 values in order: origin x, y,
z then quaternion w, x, y, z. Retail checks frame validity (VA `0x535C10`)
after consuming and storing all components. It only rebuilds the derived
rotation matrix (VA `0x535B30`) for a valid frame. PhysicsDesc ignores the
position unpack result. The core represents the wire cell and components
without deriving a matrix or rejecting an invalid transform.

Movement takes precedence even with a zero count. With a zero count only the
count word appears. Retail's PhysicsDesc accepts any nonempty byte count.
The core requires that those bytes contain a complete MovementData layout.
No alignment occurs between its bytes and the autonomous-movement word, or later
scalars and timestamps. PhysicsDesc reads its velocity, acceleration and
omega, unlike PositionPack's velocity skip. Retail compares the size at the
start of PhysicsDesc with 12 for each vector and with 32 for Position,
without subtracting bytes already consumed. Other reads, allocations (movement
length and child count), and padding are unchecked. Unused flag bits consume
nothing.

The fresh description initializes scale to 1, friction to 0.95, elasticity to
0.05 and translucency to 0 (constructor VA `0x51DFE0`, reset VA `0x51E0E0`).
Absent position becomes cell 0, origin zero and an identity quaternion.
Absent DAT references are invalid ids, and the parent location is undefined in
retail when no parent is present. The core uses zero for those absent ids and
location. Flags distinguish absent values from explicit zeros.

## PublicWeenieDesc

`PublicWeenieDesc::UnPack` (VA `0x5AE520`, reset VA `0x5ADD20`). Primary and
secondary masks belong to separate words. The object's description flags are a
third, independent word that also gates the secondary mask.

| Order | Type | Presence | Field |
|---:|---|---|---|
| 1 | u32 | always | primary mask |
| 2 | packed string | always | name |
| 3 | compressed class ID | always | weenie class |
| 4 | compressed ID, base 0x06000000 | always | icon |
| 5 | u32 | always | item type |
| 6 | u32 | always | description flags |
| 7 | align | always | end of fixed header |
| 8 | u32 | description flags & 0x04000000 | secondary mask (otherwise zero) |
| 9 | packed string | primary 0x00000001 | plural name |
| 10 | i8 | primary 0x00000002 | item capacity |
| 11 | i8 | primary 0x00000004 | container capacity |
| 12 | u16 | primary 0x00000100 | ammo type |
| 13 | u32 | primary 0x00000008 | value |
| 14 | u32 | primary 0x00000010 | useability |
| 15 | f32 | primary 0x00000020 | use radius |
| 16 | u32 | primary 0x00080000 | target type |
| 17 | u32 | primary 0x00000080 | effects |
| 18 | u8 | primary 0x00000200 | combat use |
| 19 | u16 | primary 0x00000400 | structure |
| 20 | u16 | primary 0x00000800 | maximum structure |
| 21 | u16 | primary 0x00001000 | stack size |
| 22 | u16 | primary 0x00002000 | maximum stack size |
| 23 | u32 | primary 0x00004000 | container id |
| 24 | u32 | primary 0x00008000 | wielder id |
| 25 | u32 | primary 0x00010000 | valid locations |
| 26 | u32 | primary 0x00020000 | location |
| 27 | u32 | primary 0x00040000 | priority |
| 28 | u8 | primary 0x00100000 | radar blip color |
| 29 | u8 | primary 0x00800000 | radar behavior |
| 30 | u16 | primary 0x08000000 | physics script |
| 31 | f32 | primary 0x01000000 | workmanship |
| 32 | u16 | primary 0x00200000 | burden |
| 33 | u16 | primary 0x00400000 | spell id |
| 34 | u32 | primary 0x02000000 | house owner id |
| 35 | RestrictionDB | primary 0x04000000 | housing restrictions |
| 36 | u32 | primary 0x20000000 | hook item types |
| 37 | u32 | primary 0x00000040 | monarch id |
| 38 | u16 | primary 0x10000000 | hook type |
| 39 | compressed ID, base 0x06000000 | primary 0x40000000 | icon overlay |
| 40 | compressed ID, base 0x06000000 | secondary 0x1 | icon underlay |
| 41 | u32 | primary 0x80000000 | material type |
| 42 | u32 | secondary 0x2 | cooldown id |
| 43 | f64 | secondary 0x4 | cooldown duration |
| 44 | u32 | secondary 0x8 | pet owner id |
| 45 | align | always | end of PublicWeenieDesc |

Capacities sign-extend. Combat use, radar bytes, and all u16 fields zero-extend.
Workmanship is an f32 on the wire, and the f64 cooldown may be unaligned.
Unknown secondary bits carry no bytes. Retail keeps the description flags but
discards the masks after unpacking. The core exposes `WirePrimaryMask` and
`WireSecondaryMask`. Retail first queries the reset (empty) name's packed size
(4) and requires that plus 16 before starting. It ignores both string results
and the RestrictionDB result, passing the size at the start of PublicWeenieDesc
to each, and checks the total consumed only after the final alignment. It
resets the cursor to the block start if the total exceeds the budget. The core
propagates failed nested reads.

### Packed string

`AC1Legacy::PStringBase<char>::UnPack` (VA `0x4FD460`, Pack VA `0x4FD290`)
reads a u16 byte count. A count of 0xffff is followed by a u32 byte count
instead. The count covers the following narrow string bytes. This is a byte
string, with no character-set conversion. One final NUL, if present, is removed
from the logical string. Interior NULs are kept. A one-byte NUL is a special
empty-string case in retail. The core records a stripped NUL in
`bWireHadTrailingNull`. The retail allocator supplies the storage terminator
when the wire omits it. Strings align after their payload, even when empty, and
the padding is skipped without checking its contents. On failure, the retail
string cursor can already have advanced past part or all of the length prefix.

### RestrictionDB

`RestrictionDB::UnPack` (VA `0x5AFA40`, constructor VA `0x5AFF60`) starts with
a u32 header. If its high word is zero, the entire word is a legacy boolean
(open house if nonzero, VA `0x5AF3C0`) and the monarch id remains zero.
Otherwise a u32 restriction bitmask and a u32 monarch id follow. Then a hash
table follows, with no interior padding.

| Order | Type | Field |
|---:|---|---|
| 1 | u32 | header (legacy boolean or version) |
| 2 | 2 x u32 | bitmask and monarch id, only when header's high word is nonzero |
| 3 | u32 | high byte is a bucket selector, low 24 bits are entry count |
| 4 | count x (2 x u32) | object id and restriction value |

Headers below 0x10000002 use the legacy table unpacker (VA `0x5AF800`).
The selector must be at most 32. Zero means no buckets and requires zero
entries. Otherwise the bucket count is `2^(selector - 1)`. Retail uses a
32-bit allocation size for the bucket array (VA `0x5AF4A0`), which wraps
for selectors 31 and 32. The core allocates only for entries.
Duplicate object ids fail the legacy unpack before the temporary table is
copied into the result. Its per-entry check uses the fixed post-header size
and compares against four bytes even though each pair is eight. The core
checks the entire count against the available pairs and rejects duplicate ids.

At or above 0x10000002 retail dispatches to the stream unpack wrapper (VA
`0x541380`) and the modern table serializer (VA `0x5AFD40`). It reads each
u32 with a decreasing budget (VA `0x5413A0`). The selector indexes the bucket
counts below, clamped to the last index (`0x795670` table, 23 entries):

```
11 23 47 89 191 383 761 1531 3067 6143 12281 24571 49139 98299
196597 393209 786431 1572853 3145721 6291449 12582893 25165813 50331599
```

The bucket is object id modulo bucket count. The link routine (VA `0x599310`)
starts a bucket on the first entry or when the bucket index rises, chains
after the previous wire node for equal buckets (even duplicate ids), and does
not link a falling bucket. The reader still uses that unlinked node as the
previous node for the next entry. Rising into a bucket already seen replaces
its head. Retail ignores the link result, so out-of-order entries can be
consumed yet unreachable. The core retains all pairs in `WireEntries` and the
effective pairs in `Entries` (modern bucket order, legacy wire order). It
retains the wire header and bucket selector, which retail uses only to select
and build the table.
