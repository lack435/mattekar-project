# Housing game events

The inbound [GameEvent envelope](physics-messages.md#0xf7b0-gameevent-envelope)
ends at byte 16. The housing dispatchers below see the nested type at byte 12.
All fields are little-endian. The payload column starts just after the type.

| Type | Event | Retail dispatch VA | Payload in wire order |
|---|---|---|---|
| 0x021D | House Profile | `0x6AC5E0` | u32 marker object id, HouseProfile |
| 0x0225 | House Data | `0x6AC700` | HouseData |
| 0x0226 | House Status | `0x6AB280` | u32 status word |
| 0x0227 | Update Rent Time | `0x6AB360` | i32 rent time |
| 0x0228 | Update Rent Payment | `0x6AC670` | HousePayment list |
| 0x0248 | Update Restrictions | `0x6AB390` | u8 timestamp, u32 object id, RestrictionDB |
| 0x0257 | Update House Access Restrictions | `0x6AB2E0` | HAR |
| 0x0259 | House Transaction | `0x6AB2B0` | u32 transaction word |
| 0x0271 | Available Houses | `0x6AC500` | u32 house type, signed-count list of u32 cell ids, i32 total available |

House Status and House Transaction both pass their word to the transaction
handler (`0x5867E0`). The bridge publishes House Status as an explicit no-house
reply and House Data as owned. The core preserves those as distinct event types
and keeps the status word, so absence of an event cannot be mistaken for a
no-house reply. A transaction notice alone does not update ownership.

## Available Houses

The dispatcher reads the type, calls the unsigned-word PackableList reader
(`0x48BCE0`), then reads the trailing total at the advanced cursor. The
list count is signed and nonpositive counts represent an empty list. The
total is independent of the number of cells in the list. A live ACE cottage
reply contained 387 cells for 2593 available cottages.

The housing handler (`0x586BD0`) prints the total and the plural type
in chat. It prints no coordinates for apartments. For cottages, villas
and mansions, it shows the returned outdoor cells in wire order and adds
a notice about the 400-location limit when the total exceeds 400.

The coordinate helper (`0x586AA0`, `0x497D70`) expands the two landblock
bytes to global cell coordinates at eight cells per block. The low word
is the one-based outdoor cell index, with X in the quotient and Y in the
remainder of dividing the zero-based index by eight. The label lists
north/south first, east/west second. For each axis, 1024 is the direction
threshold and the magnitude in tenths is the absolute value of the global
cell coordinate minus 1019. Unusable outdoor cell ids produce no native row.

The cottage purchase also produced a top-level
[UpdateString quality message](quality-deltas.md) containing the marker id
and the new owner name in its display text. The two words in this payload
are reversed relative to retail's target and key order. House Profile and
House Data provide the ownership state.

Update Restrictions has no padding between its timestamp, object id and
[RestrictionDB](create-object.md#restrictiondb). The handler (`0x586860`)
ignores a zero id or the local player, then uses the timestamp to decide
whether to update the loaded object's restrictions. The codec retains the
timestamp and database so its caller can apply that policy. This database
belongs to an object and has a different layout from the named guest list.

## House Profile and House Data

The House Profile dispatcher selects version 3 via `0x5BCE90`, so all nine
fixed words are present without an on-wire version. The layout read by
HouseProfile::UnPack (`0x5BCBD0`) follows the marker object id.

| Offset within HouseProfile | Type | Field |
|---:|---|---|
| 0 | u32 | property id |
| 4 | u32 | owner object id |
| 8 | u32 | profile bitmask |
| 12 | i32 | minimum level |
| 16 | i32 | maximum level |
| 20 | i32 | minimum allegiance rank |
| 24 | i32 | maximum allegiance rank |
| 28 | i32 | maintenance-free value |
| 32 | u32 | house type |
| 36 | packed narrow string | owner name |
| variable | two HousePayment lists | purchase, then rent |

HouseData::UnPack (`0x5BC6C0`) reads these fields. The property id and owner
id belong to the marker profile and are absent from this record.

| Offset within HouseData | Type | Field |
|---:|---|---|
| 0 | i32 | purchase time |
| 4 | i32 | rent time |
| 8 | u32 | house type |
| 12 | i32 | maintenance-free value |
| 16 | two HousePayment lists | purchase, then rent |
| variable | u32, 7 x f32 | cell id, origin X/Y/Z, rotation W/X/Y/Z |

The last field is full Position (`0x5AA740`), with no flags or timestamps.
Retail validates the frame after reading it, and the House Data dispatcher
forwards the data even when unpack reports failure. The codec requires all
32 bytes and returns the wire components, leaving frame validation to a
consumer that needs to use the position. Both time and maintenance-free
values are kept as signed words without interpreting their policy.

## HousePayment list

The list reader (`0x5BBE20`) reads an i32 count. A negative count means an
empty list, just like zero. Each HousePayment (`0x5BBC00`) contains i32
required, i32 paid, u32 weenie class id, then two packed narrow strings
for singular and plural names. The lists and profiles use
[legacy packed text](login-messages.md#packed-text) with four-byte alignment
relative to the start of the message. The plural name is the wire text
before any display-time pluralization. Retail's list reader passes the
original size to each row. The core checks the remaining bytes at each read.

## HAR

HAR::UnPack (`0x5B0A70`) reads the header below. With a zero high word, any
nonzero header means open house and the guest table follows immediately.
With a nonzero high word, the header is a version and two words precede
the table. Only versions at or above 0x10000002 carry a roommate list.

| Order | Type | Field |
|---:|---|---|
| 1 | u32 | header (legacy open-house word or version) |
| 2 | 2 x u32 | access bitmask and monarch id, versioned only |
| 3 | u32 | high 16 bits bucket count, low 16 bits guest count |
| 4 | guest count x GuestInfo entry | u32 guest id, i32 storage permission, packed narrow name |
| 5 | u32, count x u32 | roommate count and ids, version 0x10000002 and later only |

The bitmask's low three bits mean public open, allegiance guest access and
allegiance storage access. The guest table reader (`0x5B0C50`) allows zero
buckets only for an empty table and rejects duplicate guest ids in the
dispatcher-created HAR. GuestInfo (`0x5B0490`) uses legacy packed text.
The roommate list uses the unsigned count reader at `0x48C7F0`. Versioned
HAR ends at a four-byte boundary. Every field that precedes it is already
aligned. The core keeps the wire header, bucket count, full guest names in
wire order, storage words and roommate ids. The bridge's live access
snapshot additionally limits names and guest count and only publishes
version 0x10000002.

The codec rejects the wrong envelope, unrelated types, malformed nested
records and truncated required fields, clearing its output on failure.
It ignores bytes after a complete payload. Dispatchers that ignore the
nested unpack result can still issue notices on invalid input. The core
leaves caller state unchanged for such input.
