# Public and private quality deltas

These are inbound UI messages. All fields are little-endian. Each starts
with a u32 opcode and a u8 quality stamp.
The UI dispatcher receives a bare message or the body after the
[12-byte ordering header](first-light-messages.md). The core retains that
header when present. The table sizes start at the inner opcode.

| Opcode | Retail dispatcher VA | Fields after stamp | Total bytes |
|---|---|---|---:|
| 0x02CE UpdateInt | `0x6B0000` | u32 target object id, u32 quality key, i32 value | 17 |
| 0x02D0 UpdateInt64 | `0x6B0050` | u32 target object id, u32 quality key, i64 value | 21 |
| 0x02D2 UpdateBool | `0x6AFF00` | u32 target object id, u32 quality key, i32 boolean word | 17 |
| 0x02D6 UpdateString | `0x55B650` | u32 target object id, u32 quality key, three alignment bytes, packed narrow string | variable |
| 0x02D9 PrivateUpdateInstanceID | `0x6AF920` | u32 quality key, u32 instance id value | 13 |
| 0x02DA UpdateInstanceID | `0x6AFFB0` | u32 target object id, u32 quality key, u32 instance id value | 17 |
| 0x02DB PrivateUpdatePosition | `0x6B0230` | u32 quality key, Position value | 41 |
| 0x02D3 PrivateUpdateFloat | `0x6AF8C0` | u32 quality key, f64 value | 17 |
| 0x02D4 UpdateFloat | `0x6AFF50` | u32 target object id, u32 quality key, f64 value | 21 |
| 0x02D5 PrivateUpdateString | `0x55B650` | u32 quality key, three alignment bytes, packed narrow string | variable |
| 0x02D7 PrivateUpdateDataID | `0x6B01F0` | u32 quality key, u32 data id value | 13 |
| 0x02D8 UpdateDataID | `0x6B02C0` | u32 target object id, u32 quality key, u32 data id value | 17 |
| 0x02DC UpdatePosition | `0x6B0310` | u32 target object id, u32 quality key, Position value | 45 |

## Removals

The removal events carry the stamp and the key. Public removals also carry the
target object id before the key, and have no value. Each pair is private then
public:

- Int: 0x01D1 and 0x01D2 (`0x6AF610`, `0x6AFC60`).
- Bool: 0x01D3 and 0x01D4.
- Float: 0x01D5 and 0x01D6.
- String: 0x01D7 and 0x01D8.
- DataID: 0x01D9 and 0x01DA.
- InstanceID: 0x01DB and 0x01DC.
- Position: 0x01DD and 0x01DE.
- Int64: 0x02B8 and 0x02B9 (`0x6AF5D0`, `0x6AFC20`).

A removal shares its kind's stamp. The core erases the key from the player's
quality table, or from the target's quality deltas. The other public description
fields keep their last value, as in retail: the removal (`0x5590B0`) erases the quality
and tells the listeners, and does not touch the description. A boolean removal here also
clears the boolean's public description bit. Before #5817 the core routed none
of the removals, nor the Float, DataID, private String or public Position
updates. PrivateUpdateBool (0x02D1, `0x6AF880`) is in the
[private quality updates](shadow-state.md#private-quality-updates).

The fixed fields are unaligned. UpdateString finishes its key at byte 13.
The dispatcher aligns the pointer to the next four-byte boundary (`0x4FD1B0`),
so the string count starts at byte 16. The
[packed narrow string](login-messages.md#packed-text) carries a u16 count,
or 0xFFFF and a u32 count, and ends at the next four-byte boundary.
The core checks both alignment gaps and preserves the counted terminal-NUL
flag. Retail can still dispatch after the string unpacker reports failure.
UpdateBool preserves the full signed word, including zero and noncanonical
nonzero values. Disabling component requirements on a generated character
produced an UpdateBool for key 68 with value zero.

Position here is the [full quality position](player-description.md#qualities):
a u32 cell id, three f32 origin coordinates, and four f32 quaternion components
in w, x, y, z order. The retail unpacker (`0x5AA740`) derives a rotation matrix.
The dispatcher forwards the temporary Position even if unpacking fails. The
core requires the full record and preserves its wire components. The
fixed-offset dispatchers do not check their byte budget. The core checks all
reads, resets the result on failure and accepts trailing bytes.

## Targets and stamps

The public handlers (`0x5599A0`, `0x5599C0`, `0x5599F0`, `0x559A40`, `0x559A80`)
use the target from the wire. The
private handlers (`0x559D30`, `0x559D60`) use the current player id. An
instance id value is the property value, independent of the target. A zero
instance id is stored as a value (`0x591920`). The ordering header's object
id and sequence are separate from the quality target and stamp.

Retail looks up the target weenie before stamping. The integer setter
(`0x558C40`) stamps `key | 0x10000`, the float setter `key | 0x20000`, the DataID setter
`key | 0x60000`, the instance id setter (`0x558FA0`)
stamps `key | 0x70000`, and the position setter (`0x559030`) stamps
`key | 0x30000`. Public and private updates to the same quality of the player
use the same stamp. A quality Position updates the position property table.
Physics positions have their own messages and stamps.
The long integer setter (`0x558CD0`) stamps `key | 0xE0000` for
both UpdateInt64 and PrivateUpdateInt64. On a live luminance unlock the
public message addressed to the player carried quality 7 (maximum luminance).
The next private long integer update carried quality 6 (available luminance).
The boolean setter (`0x558D50`) stamps `key | 0xD0000` and writes the signed
word to the boolean quality table. Its public flag callback (`0x58D4B0`)
also runs on loaded objects without a quality table. It maps keys 1, 3, 22,
24, 25 and 26 to public description bits 0x4, 0x1, 0x2, 0x80, 0x400000 and
0x40 respectively. Nonzero sets the bit except for key 3 (Locked), where
zero sets the Openable bit. The string setter
(`0x558E60`) stamps `key | 0x50000` and writes the string to the target's
string quality table. The shadow records these typed values on the known
target, including other objects. In the cottage purchase capture the first
word was 1 (Name) and the second was the cottage marker's object id. The
text included the new owner's name. Retail still uses the first word as
the target. The shadow leaves the marker alone when that target is absent.
The [housing events](housing-events.md) provide the separate ownership state.
The separate SetStackSize handler (`0x5587E0`) uses `0x1000C`, the stamp of
integer quality 12 on the target. Both messages change the public stack
count. The generic integer path also writes the integer quality when the
target has a quality table. Its key 12 callback (`0x58ED50`, case target
`0x58D0F0`) copies the value to the public count. SetStackSize's setter
(`0x58DA70`) updates the public count and value without writing the integer
quality table.

Integer quality 18 (UI effects) also replaces the public description's complete
effects word. The integer callback (`0x58ED50`) maps key 18 to `0x58EDAF`,
which calls `ACCWeenieObject::SetEffects` (`0x58ED30`); that setter updates
the public word and invalidates the item's icon. The native shadow applies
the same accepted, stamped value to its public description. This is not
derived from current mana: the server supplies the effects update.
An empty Mana Stone has magical bit 0 clear. After draining an item, the
server sets it; after refilling an item, the server clears it. Both inventory
icons and the [drain-versus-refill decision](crafting.md#source-on-target)
must read the updated word without requiring a relog or new CreateObject.

Integer quality 92 (Structure) updates the item's current public count,
which the inventory uses for remaining healing-kit charges. The native
shadow copies the accepted value when it fits the public count's unsigned
16-bit field. Zero is a valid count.

The same callback copies these integers too: 1 (item type), 4 (priority), 6 and 7
(item and pack capacity), 9 (valid locations), 11 (maximum stack), 16
(useability), 19 (value), 50 and 51 (ammunition type, combat use), 91 (maximum
structure), 95 and 133 (radar colour and behaviour), 151 and 152 (hook type and
hook item types). Key 134 (killer status) goes through
`PublicWeenieDesc::SetPlayerKillerStatus` (`0x5AD870`), which clears flags 0x20,
0x200000 and 0x2000000 and sets the first for status 4, the second for 0x20 and the
third for 0x40. The data-id callback (`0x58EFB0`) copies 8 (icon), 50 (overlay), 52
(underlay) and 44 (physics script); the instance-id callback (`0x58F050`) copies 26
(monarch), 32 (house owner) and 44 (pet owner). The native shadow does the same.
Integer 10 (current location) and instance ids 2 and 3 (container, wielder) are
skipped by retail for an item the player owns or is moving; the shadow takes only
the container, and leaves the other two to the item's own move messages.

`WTimeStamper::UpdateTS` (`0x6B3CB0`) accepts the first and equal stamps.
When the unsigned byte values differ by at most 127, it accepts the greater
one. When they differ by 128 or more, it accepts the smaller one. Thus 255
to 0 advances, and at exactly 128 apart only the smaller candidate advances.

The shadow model applies deltas to the active player's quality snapshot or
to a known object's delta table. It discards that table and the object's stamps
on delete or when the same id appears with a new instance timestamp.
