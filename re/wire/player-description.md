# 0xF7B0 / 0x0013 PlayerDescription

The [GameEvent envelope](physics-messages.md#0xf7b0-gameevent-envelope) carries the
recipient object id, sequence, and event type 0x0013. The payload starts at offset
16. `CPlayerSystem::Handle_PlayerDescription` (VA `0x564440`) reads these blocks
with one cursor. Retail ignores the four unpack results. The core checks each
block, resets the whole result on failure and ignores bytes after equipment.

| Order | Block | Retail unpack VA |
|---:|---|---|
| 1 | CACQualities | `0x5941D0` |
| 2 | PlayerModule | `0x5D5B20` |
| 3 | Inventory contents (ContentProfile list) | `0x55BC20` |
| 4 | Equipment (InventoryPlacement list) | `0x5610F0` |

Little-endian throughout. Where alignment is specified, the core consumes
padding to the next four-byte boundary relative to the message start. Retail
aligns the pointer and PlayerModule zeroes the padding in place. The core
accepts padding of any value and preserves the input.

## Qualities

`CBaseQualities::UnPack` (VA `0x596E10`) reads a u32 property mask, a u32
weenie type and the present tables in this order. Bit order differs from
wire order, notably for int64, string, instance id and position.

| Mask | Value after each u32 property key | Retail table unpack VA |
|---:|---|---|
| 0x01 | i32 integer | `0x56A410` |
| 0x80 | i64 integer | `0x590EE0` |
| 0x02 | i32 boolean word (nonzero is true) | `0x52FBF0` |
| 0x04 | f64 floating-point value | `0x5910D0` |
| 0x10 | packed narrow string | `0x5923D0` |
| 0x08 | u32 data id | `0x591E80` |
| 0x40 | u32 instance id | `0x52FBF0` |
| 0x20 | u32 cell id, three f32 origin coordinates, four f32 quaternion components (w, x, y, z) | `0x592020`, Position `0x5AA740` |

Each hash table begins with u16 entry count then u16 bucket count (packed as
one u32). Zero buckets require zero entries. Each entry begins with a u32 key.
The core retains the bucket count and rejects duplicate keys, as the fresh
retail tables do. Retail can reuse its original byte budget across entries
or tables before checking the final cursor. The core checks remaining bytes
at each read and allocates for entries only.

[Narrow strings](create-object.md#packed-string) use a u16 byte length with
0xffff selecting a following u32 length, then bytes and four-byte alignment.
The core keeps interior NULs and reports whether it removed a final NUL.
Position is the full cell and frame, without PositionPack flags. Retail
validates the frame before deriving a rotation matrix. The core retains
the received components for later position validation.

After the base tables, CACQualities reads a separate u32 mask and u32 database
object id (Pack VA `0x594020`). The database object id is separate from the
recipient in the GameEvent envelope.

| Mask | Block in wire order | Retail unpack VA |
|---:|---|---|
| 0x001 | Attribute cache | `0x5CDF00` |
| 0x002 | Skill table | `0x593920` |
| 0x004 | Body | `0x5D2040`, table `0x590420` |
| 0x100 | Spellbook | `0x596AB0` |
| 0x200 | Enchantment registry | `0x594E60` |
| 0x008 | Event filter | `0x6B2CB0` |
| 0x010 | Emote table | `0x595C90`, table `0x596150` |
| 0x020 | Creation profiles | `0x590880` |
| 0x040 | Page data | `0x5D30B0` |
| 0x080 | Generator table | `0x5D1660`, list `0x5D1230` |
| 0x400 | Generator registry | `0x5D1660`, table `0x5D1460` |
| 0x800 | Generator queue | `0x5D1660`, list `0x5D17C0` |

The blocks have no shared length prefix. The retail dispatcher passes the
same available size to the optional blocks. It checks each return value.
Retail ignores unused mask bits. The core preserves both masks.

## Attributes, vitals and skills

The attribute cache starts with a u32 presence mask. Present records follow
in this order, with one record for each corresponding bit.

| Mask (per entry) | Entries in order | Fields per entry |
|---|---|---|
| 0x01, 0x02, 0x04, 0x08, 0x10, 0x20 | strength, endurance, quickness, coordination, focus, self | u32 ranks from spent points, u32 initial level, u32 points spent |
| 0x40, 0x80, 0x100 | health, stamina, mana | the same three u32s, then u32 current value |

Attribute and SecondaryAttribute unpack VAs are `0x5CBB20` and `0x5CBBC0`.
The cache precomputes the total size of present records. There is no padding
between records and no bytes for unused mask bits.

Skills use the hash table layout above. A u32 skill id precedes each 28-byte
Skill record (`0x5CBA30`).

| Type | Field |
|---|---|
| u32 | low 16 bits are ranks, high 16 bits are the format version |
| u32 | advancement class (training) |
| u32 | experience spent |
| u32 | initial level |
| i32 | resistance of last check |
| f64 | time elapsed since last use |

Retail converts the elapsed time into its timebase by subtracting it from
the current clock. It also recalculates ranks (`0x5CB930`), then for version
0 adds a nonzero wire initial level to spent experience with saturation and
recalculates ranks again (`0x5CB8D0`), clearing the initial level. The core
exposes these as wire values and does no experience or clock calculations.

## Spellbook and enchantments

The spellbook uses the same hash table header, followed by a u32 spell id and
a SpellBookPage per entry (VAs `0x5968F0` and `0x5CD1B0`). A page starts with
an f32. If it is at least 2.0, its value minus 2.0 is the casting likelihood.
Otherwise (including NaN), retail discards it and uses the following f32
instead. The core retains the first word as raw bits and requires the second
float for the old layout. Retail checks only four bytes at entry to the
page unpacker, even for the old eight-byte layout.

The enchantment registry has a u32 mask, with blocks in this order.

| Mask | Block |
|---:|---|
| 0x1 | Multiplicative list |
| 0x2 | Additive list |
| 0x8 | Cooldown list |
| 0x4 | One vitae enchantment |

Each list (`0x4B8910`) starts with an i32 count and contains that many
Enchantment records (`0x5CBF70`). A negative count is an empty list in
retail. Vitae carries no count. The registry recomputes helpful and harmful
totals from the additive and multiplicative lists. Those totals are derived.

| Type | Field |
|---|---|
| u32 | enchantment id |
| u32 | low 16 bits are spell category, high 16 bits are format version |
| i32 | power level |
| f64 | start-time offset from the receiving clock |
| f64 | duration |
| u32 | caster id |
| f32 | degradation modifier |
| f32 | degradation limit |
| f64 | last-degraded offset from the receiving clock |
| u32 | stat modifier type |
| u32 | stat modifier key |
| f32 | stat modifier value (`StatMod::UnPack`, VA `0x5B75E0`) |
| u32 | spell set id, only if version is at least 1 |

The start and last-degraded fields are offsets that retail adds to its
clock. The core keeps the offsets. The fixed record is 60 bytes, or 64
with a spell set. Retail's initial guard checks only 48 bytes and reuses the
list's original budget. Retail reuses a temporary record across a list and
only assigns its spell set id when the version carries one. The core
represents that field as absent for every version-0 record.

## Body, event filters, creation and pages

Body is a legacy hash table keyed by body part. A BodyPart (`0x5D22A0`)
contains a u32 selection-data presence word, i32 damage type, i32 damage
value, f32 damage variance, nine i32 armor values (base, slash, pierce,
bludgeon, cold, fire, acid, electric, nether, VA `0x5D2540`), and i32 body
height. A nonzero presence word appends 12 f32 selection weights
(`0x5D2690`), ordered by left front, right front, left back, right back,
with high, medium and low in each group.

EventFilter contains an unsigned u32 count then u32 event ids. It can carry
repeated ids. Retail checks the size against the old count before reading
the new count, then reads the new list. The core checks the new count.

Creation profiles are a signed-count list. Each profile (`0x5CD320`) is
24 bytes in this order: u32 weenie class id, u32 palette, f32 shade (or
probability), u32 destination (or regeneration algorithm), i32 stack size
(or amount), i32 try-to-bond word. The last field appears second in memory.

PageDataList starts with i32 maximum pages, i32 maximum characters per page,
and an i32 page count. Each page (`0x5D3460`) has a u32 author id, packed
author name and account strings, and a u32 format word. In the legacy form
(high half other than 0xffff) this word doubles as the text-present word,
with ignore-author zero. The writer uses 0xffff0002 followed by separate u32
text-present and ignore-author words. Other 0xffff versions leave both fields
at their new-page defaults (1 and 0, respectively). A nonzero text-present
word in any form is followed by a packed page text string. The core retains
the format and presence words, including noncanonical Boolean values.
Retail ignores nested page/string return values.

## Emote table

The outer legacy hash table has u32 keys and a signed-count list of EmoteSets
per key. Each set starts with u32 category and f32 probability. The category
inside each set drives the layout, independently of the table key. The
byte dispatch table following `0x597520` indexes category minus one.

| Categories | Fields before the signed-count list of Emotes |
|---|---|
| 1, 6 | u32 weenie class id |
| 2 | u32 vendor type |
| 5, 39 | u32 style, u32 substyle |
| 12, 13, 22, 23, 27-38 | packed quest string |
| 15 | f32 minimum health, f32 maximum health |
| all others | none |

Each Emote (`0x5CF900`) starts with u32 type, f32 delay, f32 extent, then
the fields below in order. Packed strings use the legacy narrow encoding.
The Frame (`0x535EE0`) is three f32 origin components and four f32 quaternion
components (w, x, y, z). Position adds a leading u32 cell id.

| Types | Additional fields |
|---|---|
| 0, 12, 15, 57, 66, 72, 77, 78, 101, 116, 117, 124, 125 | none |
| 1, 8, 10, 13, 16-18, 20-26, 31, 51, 58, 60, 61, 64, 65, 67, 68, 79-81, 83, 88, 121, 122, 126, 127 | message |
| 2, 62 | u64 amount, u64 hero experience |
| 3, 74 | CreationProfile |
| 4, 6, 11, 87 | Frame |
| 5, 52 | u32 motion |
| 7 | u32 physics script |
| 9 | u32 sound |
| 14, 19, 27, 73 | u32 spell id |
| 28, 29 | u32 amount, u32 stat |
| 30, 59, 71, 82, 123 | message, u32 minimum, u32 maximum |
| 32, 33, 70, 84-86, 89, 102-109 | message, u32 amount |
| 34, 47, 48, 90, 119, 120 | u32 amount |
| 35, 45, 46 | message, u32 stat |
| 36, 39-44 | message, u32 minimum, u32 maximum, u32 stat |
| 37 | message, f64 minimum, f64 maximum, u32 stat |
| 38, 75 | message, test string, u32 stat |
| 49 | f64 percent, u64 minimum, u64 maximum, i32 display |
| 50 | u32 stat, f64 percent, u32 minimum, u32 maximum, i32 display |
| 53-55, 69 | u32 stat, u32 amount |
| 56 | u32 wealth rating, u32 treasure class, i32 treasure type |
| 63, 99, 100 | Position |
| 76 | message, CreationProfile |
| 110 | u32 stat |
| 111 | u32 amount |
| 112, 113 | u64 amount |
| 114 | message, u64 minimum, u64 maximum, u32 stat |
| 115 | u32 stat, u64 amount |
| 118 | u32 stat, f64 percent |

The dispatch table rejects 91-98 and types above 127. Several branches use
the original size after advancing, and others read fields with no size
check. Retail also calls `Emote::IsValid` (`0x5CE970`) on completed records.
The core retains the fields of structurally valid actions, including values
the game would reject for execution. It does not apply the action or fix up
its frame. All lists in this section treat negative counts as empty.

## Generators

| Block | Layout |
|---|---|
| Table | i32 count, then GeneratorProfile (`0x5D1950`) records of f32 probability, u32 type, f64 delay, i32 initial create count, i32 maximum count, u32 when-create, u32 where-create, i32 stack size, u32 palette template, f32 shade, Position, u32 slot |
| Registry | Legacy hash table keyed by u32 object id, each GeneratorRegistryNode (`0x5D1C60`) is u32 weenie/treasure type id, f64 timestamp, i32 treasure-type word, u32 slot, i32 checkpointed word, i32 shop word, i32 amount |
| Queue | i32 count, then GeneratorQueueNode (`0x5D1D60`) records of u32 slot and f64 scheduled time |

GeneratorProfile is 80 bytes without in-memory padding. Its unpacker can
return success without consuming bytes when the supplied size is too small.
The core requires the full record. Registry nodes are 32 bytes, queue nodes
12. Negative list counts are empty.

## Character options and favorites

PlayerModule reads a u32 module mask and a u32 primary character-options
bitfield. The remainder is in this order.

| Presence | Fields |
|---|---|
| 0x001 | Shortcut list (`0x5D6930`), i32 count and records of i32 slot, u32 object id, u32 spell id |
| always | First favorite-spells list |
| 0x004, else 0x010, else 0x400 | 4, 6, or 7 more favorite-spells lists, respectively |
| 0x008 | Desired component table (`0x5D5E40`), u32 component data id and i32 amount per entry |
| 0x020 | u32 spellbook filters (default 0x3fff) |
| 0x040 | u32 second character-options bitfield (default 0x02948700) |
| 0x080 | Packed legacy timestamp-format string |
| 0x100 | Generic options data (`0x6B8880`) |
| 0x200 | Serialized gameplay property collection (`0x5D6220`, `0x5D60D0`) |
| always | Four-byte alignment |

Each favorite-spells list (`0x48BCE0`) has an i32 count then u32 spell ids.
Only one of the three count flags wins (in the order above). The retail
writer sets 0x400 to write all eight lists. Negative list counts consume
only the count word. Retail only installs shortcuts for slots 0 to 17,
replacing a previous shortcut in the same slot. The core keeps the wire
shortcut list. Generic options can override the legacy timestamp format
through string key 1. The core retains both sources. Generic options data
starts with a u32 mask, followed by hash tables in mask order 1, 2, 4, 8
for i32, boolean word, f64 and packed narrow string values, respectively.

Retail ignores the individual reads' results and checks the total after
alignment. The core rejects a failed nested read.

### Gameplay options archive

The archive starts directly at the cursor. There is no outer length word.
The PackUsingSerialize receiver (`0x5D6220`) opens a byte-packed
AutoStoreVersionArchive over the remaining bytes and advances by its used
size after finalization. The version header (`0x410630`) is a u32:

| Header bit 31 | Low 30 bits | Archive after the property collection |
|---|---|---|
| clear | Inline Core version (token 0x436f7265) | No footer |
| set | Footer offset from start of archive | u32 count and that many (u32 token, u32 version) pairs |

Both paths ignore bit 30 when interpreting the header. An inline version
is any 30-bit value, including zero. The footer is read ahead of the properties,
then retail restores the cursor just after the header. Footer finalization
(`0x4106F0`) requires the property cursor to match the original footer
offset exactly and advances past the version row. Pairs are emitted in
reverse internal order (`0x410590`). The core retains wire order, the raw
header and the entire version row, including unknown tokens and the absence
of Core. These gameplay value serializers do not branch on the Core version.

PropertyCollection (`0x5D60D0` -> `0x682420` -> `0x429760`) starts with
a u8 bucket-prime index (0 through 22) and a compressed u32 entry count
(`0x401A80`). Each entry has a u32 hash key, a separate u32 property name
id (`0x42A330`), and the value selected by that name. The key and name need
not match. The core rejects duplicate table keys. The type comes from the
installed DAT's MasterProperty descriptors (0x39000001), with no type or
length tag on the wire. For the gameplay option group, the descriptors are:

| Name id | Wire value |
|---|---|
| 0x000000d2, 0x1000008c | Array (`0x4282C0`): u32 item count, then named values (u32 name and value, no separate key) |
| 0x000000d3, 0x1000008b | Struct: nested property collection with the same hash header and key/name pairs |
| 0x000000d4, 0x000000d5, 0x1000008d | Localized StringInfo, described below |
| 0x000000d6 | u32 enum |
| 0x000000d7-0x000000da, 0x10000080-0x10000081 | f32 |
| 0x000000db, 0x10000086-0x10000089 | i32 |
| 0x1000007f | u64 text-type bitfield |
| 0x1000008a | u8 visibility word |

Name zero is an empty BaseProperty with no value. Other unknown names are
rejected because the decoder has no way to determine their value size. The
placement array (0x1000008c) holds per-chat-window structs (0x1000008b).

Compressed unsigned integers use 1 byte for a first byte below 0x80.
With prefix bits 10, a second byte supplies the low 8 bits and the first
supplies the upper 6. With prefix bits 11, these same 14 bits are followed
by a little-endian u16 containing the low 16 bits. The core accepts longer
encodings of a small value as retail does. These values and nested fields have
no padding. The outer PlayerModule still aligns the inventory to four bytes.

StringInfo (`0x42E0D0`) starts with a u8 override. Override 1 carries an
archive wide string. All other overrides carry u32 string id then u32 table
id. Next is a u8 token flag, 0 or 1. Flag 1 carries three archive narrow
strings (token, English text, comment). Archive strings have a compressed
count of bytes or UTF-16 code units, with no padding or implicit terminator.
Finally, a variables table (`0x42D780`) uses the same bucket index and
compressed count. An entry starts with a u32 key, u16 allocation type
(`0x42CB70`) and then u16 stored type and u32 variable id (`0x42F0E0`).
The allocation type determines the size, including when the stored type differs.

| Allocation type | Fields after variable id |
|---|---|
| 1 | nested StringInfo |
| 2 | f64 value, u16 precision |
| 3 | f64 value, u16 precision, u8 grouping, u16 base |
| 4, 5, 6, 7 | one 64-bit integer |

The allocator jump table (`0x42ED90`) groups 5 with 4 and 7 with 6, so it
uses the unformatted integer reader for those tags. Other allocation types
produce a null value in retail. The core rejects them, and bounds recursion
through options and localized strings.

## Inventory contents and equipment

Both lists start with an i32 count, and retail treats negative counts as
empty. ContentProfile (`0x6B0DE0`) is u32 object id then u32 container
properties. InventoryPlacement (`0x4A38C0`) is u32 object id, u32 location
mask, u32 priority. There is no padding or terminator. Retail passes the
list's initial size to every entry, and InventoryPlacement does not check
it. The core verifies that the entire counted list fits before allocating.
