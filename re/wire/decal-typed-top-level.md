# Decal typed top-level messages

The native Decal host's `IMessage` decodes an inbound top-level message (any
opcode other than the `F7B0` game event) when the installed Decal 2.9.8.3
`messages.xml` declares it and a published installed-plugin reader needs it.
Unlike a game event, the root has no `character`, `sequence`, or `event`: its
first schema field starts at offset 4, right after the opcode, and the opcode
itself is not a field (`Value("type")` is empty). Other top-level messages stay
raw-only; #6993 ranks the UtilityBelt readers still to cover.

Packed strings follow the
[KillerNotification form](decal-server-chat.md#decal-typed-killernotification):
a u16 count (`0xFFFF` escapes to a u32), Windows-1252 bytes kept in full, and
padding to four bytes, with `RawValue` spanning all three. Native keeps any
packet without its whole last field, padding included, raw-only.

## WorldInfo

`F7E1` ([WorldInfo](login-messages.md#world-info-motd-and-friendsupdate)) has
three fields: DWORD `players` at offset 4, DWORD `unknown` at offset 8, and the
packed String `server` at offset 12. The DWORDs return `VT_I4` with all 32 bits
preserved; `server` returns `VT_BSTR`.

An offline x86 replay through the installed Adapter over generated packets
returned `Coldeve`, an empty name, and a high-bit `unknown` unchanged, with
`IMessage.Type` 0xF7E1 and `Count` 3. Bytes after the padding left every field
unchanged. It rejected a packet ending inside `unknown` or inside the name. A
packet ending before the name's padding still returned the name, but
`RawValue("server")` threw; native keeps it raw-only.

UtilityBelt's loader [FilterCore](https://gitlab.com/utilitybelt/utilitybelt/-/blob/master/UBLoader/FilterCore.cs#L402-418)
reads `server` and, with the account from the character list, loads its
per-server, per-account settings. A host that attaches late still receives
WorldInfo through the transport's
[replay log](native-decal-actions.md#late-attach-the-replay-log-5578).

## CharacterList

The installed schema declares `F658`
([CharacterList](login-messages.md#0xf658-characterlist)) with an older layout
than the wire. Its root has eight fields: DWORD `unknown1` at offset 4, DWORD
`characterCount`, the vector `characters`, then DWORDs `unknown2` and
`slotCount`, the packed String `zonename`, and DWORDs `turbineChatEnabled` and
`unknown3`. `characters` holds `characterCount` structures named by zero-based
decimal index, each with DWORD `character`, String `name`, and DWORD
`deleteTimeout`. DWORDs return `VT_I4` with all 32 bits preserved and strings
`VT_BSTR`. Each member's begin and end offsets are absolute packet offsets.

The schema has no deleted-character list. `unknown2` is the wire's deleted
count, and the schema reads on as if that list were empty. With no deleted
characters the fields line up with the wire: `slotCount` is the allowed count,
`zonename` the account name, and the two trailing DWORDs the Turbine Chat and
Throne of Destiny words. With a deleted character, the installed Adapter
returned that character's ID as `slotCount`, its name as `zonename`, and its
greyed seconds as `turbineChatEnabled`. Native follows the schema the same way
rather than correcting the layout, so a plugin reads the same values on both.

An offline x86 replay through the installed Adapter over generated packets
confirmed the names, order, types, raw slices and member offsets for zero, one,
and two characters, including a high-bit ID. It rejected a count larger than
the packet could hold, a count with the high bit set, and a packet ending
inside the last DWORD or earlier. Bytes after `unknown3` left every field
unchanged. Native keeps any such packet raw-only.

UtilityBelt's loader [FilterCore](https://gitlab.com/utilitybelt/utilitybelt/-/blob/master/UBLoader/FilterCore.cs#L402-418)
takes the account from `zonename`, up to any `:`, to pair with the WorldInfo
server. The replay log keeps the latest CharacterList for a late host.

## RemoveObject

`0x0024` ([Remove item](inventory-events.md)) has one field: DWORD `object` at
offset 4, the removed object's IID. It returns `VT_I4` with all 32 bits
preserved, and `RawValue` exposes its four bytes.

An offline x86 replay through the installed Adapter returned a high-bit IID
unchanged, with `Count` 1, and ignored bytes after it. It rejected a packet
ending inside `object`; native keeps it raw-only.

UtilityBelt reads `object` in [ActionQueue](https://gitlab.com/utilitybelt/utilitybelt/-/blob/master/UtilityBelt/Lib/ActionQueue.cs#L56-58)
to finish a pending item action, in [Looter](https://gitlab.com/utilitybelt/utilitybelt/-/blob/master/UtilityBelt/Tools/Looter.cs#L360-363)
to record a looted stack, and in [AutoVendor](https://gitlab.com/utilitybelt/utilitybelt/-/blob/master/UtilityBelt/Tools/AutoVendor.cs#L561-566)
for a sold item.

## UpdateInstanceID

`0x02DA` ([UpdateInstanceID](quality-deltas.md)) has four fields with no
alignment after the stamp: BYTE `sequence` at offset 4, then DWORDs `object`,
`key`, and `value` at offsets 5, 9, and 13. `sequence` returns `VT_UI1`, the
DWORDs `VT_I4` with all 32 bits preserved, and each `RawValue` exposes the
field's own one or four bytes.

An offline x86 replay through the installed Adapter returned a high-bit
`object` and the container key 2 unchanged, with `Count` 4, and ignored bytes
after `value`. It rejected a packet ending inside `value`; native keeps it
raw-only.

UtilityBelt reads `key` and `object` in [ActionQueue](https://gitlab.com/utilitybelt/utilitybelt/-/blob/master/UtilityBelt/Lib/ActionQueue.cs#L59-61)
to finish a pending item action when an item's container changes, and also
`value`, the new container, in [AutoVendor](https://gitlab.com/utilitybelt/utilitybelt/-/blob/master/UtilityBelt/Tools/AutoVendor.cs#L580)
to count an item bought into the player's pack.

## SetStackSize

`0x0197` ([Set stack size](inventory-events.md)) uses the same unaligned form:
BYTE `sequence` at offset 4, then DWORDs `item`, `count`, and `value` at
offsets 5, 9, and 13. `sequence` returns `VT_UI1`, the DWORDs `VT_I4` with all
32 bits preserved, and each `RawValue` exposes the field's own bytes.

An offline x86 replay through the installed Adapter returned a high-bit
`item`, a count of 23, and an all-ones `value` unchanged, with `Count` 4. It
rejected a packet ending inside `value`; native keeps it raw-only.

UtilityBelt reads `item` in [ActionQueue](https://gitlab.com/utilitybelt/utilitybelt/-/blob/master/UtilityBelt/Lib/ActionQueue.cs#L65-67)
to finish a pending item action. [AutoVendor](https://gitlab.com/utilitybelt/utilitybelt/-/blob/master/UtilityBelt/Tools/AutoVendor.cs#L568-577)
reads `item` and `count` to track the pyreals a purchase spent.

## SoundEvent

`F750` ([SoundEvent](physics-messages.md#0xf750-soundevent)) has three fields:
DWORDs `object` and `effect` at offsets 4 and 8, the object IID and the sound
type, then the f32 `parameter` at offset 12, the volume. The DWORDs return
`VT_I4` with all 32 bits preserved; `parameter` returns `VT_R4`.

An offline x86 replay through the installed Adapter returned a high-bit
`object`, sound type 148 and volume 1 unchanged, with `Count` 3. It rejected a
packet ending inside `parameter`; native keeps it raw-only.

UtilityBelt [Looter](https://gitlab.com/utilitybelt/utilitybelt/-/blob/master/UtilityBelt/Tools/Looter.cs#L371-388)
reads `object` and `effect` to follow its target chest's lock sounds: 148 as
locked (or closed while closing) and 147 as unlocked.

## SetState

The schema splits `F74B` ([SetState](physics-messages.md#0xf74b-setstate)) into
five fields: DWORD `object` at offset 4, then WORDs `portalType`, `unknown_1`,
`logins`, and `loginPortals` at offsets 8, 10, 12, and 14. `portalType` and
`unknown_1` are the low and high halves of the physics state flags; `logins`
and `loginPortals` are the instance and state timestamps. `object` returns
`VT_I4` with all 32 bits preserved and each WORD `VT_I2` (signed), with
`RawValue` the field's own bytes.

An offline x86 replay through the installed Adapter returned the player IID,
`portalType` 17424 (flags 0x4410, Hidden set), and both timestamps unchanged,
with `Count` 5. It rejected a packet ending inside `loginPortals`; native keeps
it raw-only.

UtilityBelt [Plugin](https://gitlab.com/utilitybelt/utilitybelt/-/blob/master/UtilityBelt/Tools/Plugin.cs#L503-510)
reads `object` and `portalType`, as a `short`, to finish a portal attempt when
the player enters portal space (17424).

## UpdateSkill

`0x02DD` ([skill record](shadow-state.md)) has three root fields with no
alignment after the stamp: BYTE `sequence` at offset 4, DWORD `key` (the skill
ID) at offset 5, and the structure `value` spanning offsets 9 to 37. `value` is
the schema's 28-byte SkillData, the same structure as a PlayerDescription skill
entry: WORDs `raised` and `unknown1`, DWORDs `state`, `xp`, `bonus`, and
`diff`, and the double `unknown2`. `sequence` returns `VT_UI1`, WORDs `VT_I2`,
DWORDs `VT_I4` with all 32 bits preserved, and the double `VT_R8`.

An offline x86 replay through the installed Adapter returned skill 43 as
specialized (`state` 3), a negative `diff`, and `unknown2` 1.5 unchanged, with
`Count` 3 and seven `value` members. It rejected a packet ending inside
`unknown2`; native keeps it raw-only.

UtilityBelt's loader [FilterCore](https://gitlab.com/utilitybelt/utilitybelt/-/blob/master/UBLoader/FilterCore.cs#L375-382)
reads `key` and `value.state` to keep each skill's training state, which its
VTank extensions use.

## VectorUpdate

The schema names `F74E` ([VectorUpdate](physics-messages.md#0xf74e-vectorupdate))
with an older reading of the wire, but its widths line up: DWORD `object` at
offset 4, DWORD `unknown_1` at 8, floats `heading` and `height` at 12 and 16,
DWORDs `unknown_3`, `unknown_4`, and `unknown_5` at 20, 24, and 28, then WORDs
`logins` and `sequence` at 32 and 34. On the wire those slots are the object
IID, the velocity's x, y, and z, the angular velocity's x, y, and z, and the
instance and vector timestamps, so `unknown_1` and the `unknown_3` to
`unknown_5` DWORDs carry float bits. Native follows the schema's names and
types rather than the wire's. DWORDs return `VT_I4` with all 32 bits preserved,
floats `VT_R4`, and WORDs `VT_I2` (signed), with `RawValue` the field's own
bytes.

An offline x86 replay through the installed Adapter returned the player IID,
float bits in `unknown_1` and `unknown_5` as signed integers, a negative
`heading`, and an all-ones `sequence` as -1, with `Count` 9. It ignored a byte
after `sequence` and rejected a packet ending inside it; native keeps that
packet raw-only.

UtilityBelt [Looter](https://gitlab.com/utilitybelt/utilitybelt/-/blob/master/UtilityBelt/Tools/Looter.cs#L364-370)
reads `object` and counts a player VectorUpdate as a jump while it waits on a
container.

## DeleteObject

`F747` ([DeleteObject](physics-messages.md#0xf747-deleteobject)) has two
fields: DWORD `object` at offset 4, the removed object's IID, and DWORD
`unknown` at offset 8. `unknown` spans the wire's u16 instance stamp and the
two padding bytes after it, so a server that pads with zeros gives the stamp.
Both return `VT_I4` with all 32 bits preserved, and `RawValue` the field's own
four bytes.

An offline x86 replay through the installed Adapter returned a high-bit
`object` and stamp 5 unchanged, with `Count` 2, and ignored a byte after
`unknown`. It rejected a packet ending inside `unknown`, including an unpadded
10-byte one, and inside `object`; native keeps such a packet raw-only.

UtilityBelt [DungeonMaps](https://gitlab.com/utilitybelt/utilitybelt/-/blob/master/UtilityBelt/Tools/DungeonMaps.cs#L569-574)
reads `object` to drop a deleted object from the map's tracked markers.

## UpdateBool

`0x02D2` ([UpdateBool](quality-deltas.md)) has the UpdateInstanceID form: BYTE
`sequence` at offset 4, then DWORDs `object`, `key`, and `value` at offsets 5,
9, and 13, the target, the boolean quality, and its full signed word.
`sequence` returns `VT_UI1`, the DWORDs `VT_I4` with all 32 bits preserved, and
each `RawValue` exposes the field's own bytes.

An offline x86 replay through the installed Adapter returned a high-bit
`object`, the Locked key 3 with value 1, and an all-ones `key` and `value` as
-1, with `Count` 4, and ignored a byte after `value`. It rejected a packet
ending inside `value`; native keeps it raw-only.

UtilityBelt [Looter](https://gitlab.com/utilitybelt/utilitybelt/-/blob/master/UtilityBelt/Tools/Looter.cs#L390-392)
reads `object` and `value` for its target chest's lock state. It does not act
on them yet, but a raw-only message would fail the read.

## CreateObject

`F745` ([CreateObject](create-object.md)) has four root fields: DWORD `object`
at offset 4, then the structures `model`, `physics`, and `game`. The installed
schema declares each block's fields in the order below; a masked field is
present only when its mask bit is set in the named word, and sits directly in
its structure among the always-present fields, not in a structure of its own.

Schema primitives used here:

- BYTE returns `VT_UI1`, WORD `VT_I2` (signed), DWORD `VT_I4` with all 32 bits
  preserved, float `VT_R4`, and String `VT_BSTR` (the
  [KillerNotification form](decal-server-chat.md#decal-typed-killernotification),
  padding included).
- PackedDWORD reads a u16. With bit 15 clear that is the value; otherwise a
  second u16 follows and the value is `((first & 0x7FFF) << 16) | second`. No
  resource base is added. It returns `VT_I4`; `RawValue` is two or four bytes.
- A vector is a structure whose members are structures named by zero-based
  decimal index, each holding that element's fields. A vector of BYTEs holds
  one-field structures named `byte`.
- An align consumes padding to a four-byte boundary of the message. When it
  directly follows a field in the schema, that field's `RawValue` and end
  offset take in the padding; after a vector or masked fields the padding
  belongs only to the enclosing structure. No align follows the movement bytes.

`model` (ModelData) is BYTEs `eleven`, `paletteCount`, `textureCount`, and
`modelCount`; PackedDWORD `palette` when `paletteCount` is nonzero; vector
`palettes` of `paletteCount` {PackedDWORD `palette`, BYTEs `offset`,
`length`}; vector `textures` of `textureCount` {BYTE `index`, PackedDWORDs
`old`, `new`}; vector `models` of `modelCount` {BYTE `index`, PackedDWORD
`model`}; then an align. The schema does not check the 0x11 marker.

`physics` (PhysicsData) is DWORDs `flags` and `unknown` (the physics state),
then by `flags`:

| Mask | Fields |
|---|---|
| 0x10000 | DWORD `byteCount`, vector `bytes` of `byteCount` BYTEs, DWORD `unknown10000` |
| 0x20000 | DWORD `unknown20000` |
| 0x8000 | structure `position`: DWORD `landcell`, floats `x`, `y`, `z`, `wQuat`, `xQuat`, `yQuat`, `zQuat` |
| 0x2 | DWORD `animations` |
| 0x800 | DWORD `sounds` |
| 0x1000 | DWORD `unknown1000` |
| 0x1 | DWORD `model` |
| 0x20 | DWORDs `equipper`, `equipperSlot` |
| 0x40 | DWORD `equippedCount`, vector `equipped` of {DWORDs `item`, `slot`} |
| 0x80 | float `scale` |
| 0x100 | DWORD `unknown100` |
| 0x200 | DWORD `unknown200` |
| 0x40000 | float `unknown40000` |
| 0x4 | floats `dx`, `dy`, `dz` |
| 0x8 | floats `unknown8_1`, `unknown8_2`, `unknown8_3` |
| 0x10 | floats `rx`, `ry`, `rz` |
| 0x2000 | DWORD `unknown2000` |
| 0x4000 | DWORD `unknown4000` |

then WORDs `unknown1` to `unknown9` (the nine timestamps) and an align.

`game` (GameData) is DWORD `flags1`, String `name`, PackedDWORDs `type` (the
weenie class) and `icon`, DWORDs `category` (item type) and `behavior`
(description flags), and an align. DWORD `flags2` follows when `behavior` has
0x04000000. Then, by `flags1` unless marked `flags2`:

| Mask | Fields |
|---|---|
| 0x1 | String `namePlural` |
| 0x2 | BYTE `itemSlots` |
| 0x4 | BYTE `packSlots` |
| 0x100 | WORD `ammunition` |
| 0x8 | DWORD `value` |
| 0x10 | DWORD `unknown10` |
| 0x20 | float `approachDistance` |
| 0x80000 | DWORD `usableOn` |
| 0x80 | DWORD `iconHighlight` |
| 0x200 | BYTE `wieldType` |
| 0x400 | WORD `uses` |
| 0x800 | WORD `usesLimit` |
| 0x1000 | WORD `stack` |
| 0x2000 | WORD `stackLimit` |
| 0x4000 | DWORD `container` |
| 0x8000 | DWORD `equipper` |
| 0x10000 | DWORD `equipPossible` |
| 0x20000 | DWORD `equipActual` |
| 0x40000 | DWORD `coverage` |
| 0x100000 | BYTE `unknown100000` |
| 0x800000 | BYTE `unknown800000` |
| 0x8000000 | WORD `unknown8000000` |
| 0x1000000 | float `workmanship` |
| 0x200000 | WORD `burden` |
| 0x400000 | WORD `spell` |
| 0x2000000 | DWORD `owner` |
| 0x4000000 | structure `acl`: DWORDs `flags`, `open`, `allegiance`, WORDs `guestCount`, `guestLimit`, vector `guestList` of `guestCount` {DWORDs `guest`, `storage`} |
| 0x20000000 | WORDs `hookTypeUnknown`, `hookType` |
| 0x40 | DWORD `monarch` |
| 0x10000000 | WORD `hookableOn` |
| 0x40000000 | PackedDWORD `iconOverlay` |
| flags2 0x1 | PackedDWORD `iconUnderlay` |
| 0x80000000 | DWORD `material` |
| flags2 0x2 | DWORD `cooldownId` |
| flags2 0x4 | DWORD `cooldown_unk2`, WORDs `cooldown_unk3`, `cooldown_unk4` |
| flags2 0x8 | DWORD `cooldown_unk5` |

then an align. Where the schema differs from the wire, native follows the
schema as the stock Adapter does: movement reads `unknown10000` even with a
zero byte count, `unknown20000` is read whenever its bit is set, the f64
cooldown splits into a DWORD and two WORDs, and `acl` reads three header
DWORDs whatever the house restriction header holds. Absent `flags2` counts as
zero.

An offline x86 replay through the installed Adapter over generated packets
confirmed the names, order, types, raw slices, and member offsets: a minimal
object, long and short PackedDWORDs with bit 14 set, every ModelData vector,
every PhysicsData mask together (three movement bytes, two equipped children),
movement with a zero count, every `flags1` bit with and without `flags2` and its
four bits, a house with two guests, and item, creature, player, and house shapes
laid out as the wire carries them. Bytes after the final padding left every
field unchanged, and a 0x12 marker was accepted. It rejected a packet ending
inside `physics` or `game`, and an `equippedCount` of 0x10000000; native keeps
those raw-only, and also any vector count the remaining bytes cannot hold. A
packet missing only the final GameData padding still decoded there, with
`game` ending past the packet; native keeps it raw-only.

UtilityBelt reads `object` in [ActionQueue](https://gitlab.com/utilitybelt/utilitybelt/-/blob/master/UtilityBelt/Lib/ActionQueue.cs#L62-64)
to finish a pending item action, and `game.flags1`, `game.container`, and
`game.stack` in [AutoVendor](https://gitlab.com/utilitybelt/utilitybelt/-/blob/master/UtilityBelt/Tools/AutoVendor.cs#L602-623)
to count items bought into the pack. Mag-Tools' world object logger reads
`object`.

## Login state: EnterGameServerReady, logoff and CharacterError

The installed schema declares no `F7DF`
([EnterGameServerReady](login-messages.md)) and no inbound `F653` (the logoff
acknowledgment, [no fields after the opcode](first-light.md)). On stock, Decal's
own network service still hands both to installed native filters by `Type`,
since there is nothing to parse. Native delivers them typed with no fields:
`Count` 0 and `Type` the opcode. Bytes after the opcode are ignored. That holds
in both directions: the client's own `F653` carries the character ID at offset
4, but with no schema field for it a filter on stock reads none either, so
native does not invent one.

`F659` ([CharacterError](login-messages.md)) has one field, DWORD `reason` at
offset 4, returned as `VT_I4` with all 32 bits preserved. An offline x86 replay
through the installed Adapter returned reason 5 and a high-bit reason unchanged
with `Count` 1, and ignored a byte after `reason`. It rejected a packet ending
inside `reason`; native keeps it raw-only.

The installed SpellFilter (#7026) acts on all three by `Type` alone. `F7DF`
marks the character in game, and `F653` and `F659` clear that mark and the known
spells. `SpellKnown` answers only while the mark is set, from the spellbook read
out of PlayerDescription and the learn and forget events
([Decal typed spellbook events](magic-combat-events.md#decal-typed-spellbook-events)).
With `F7DF` raw-only, a native host never set the mark, so `SpellKnown` stayed
false for every spell. An offline replay with the same PlayerDescription answered
true for its spells once `F7DF` arrived.

## Chat and simple top-level messages (#7047 batch 7)

The rest of the installed schema's top-level messages are typed in batches
under #7047, by the same rules: schema names, `VT_I4` DWORDs, `VT_I2` WORDs,
`VT_R4` floats, packed Strings, and raw-only for a packet that ends inside a
field (stock rejects it).

| Opcode | Fields |
|---|---|
| `019E` | String `text`; DWORDs `killed`, `killer` |
| `01E0`, `01E2` | DWORD `sender`; Strings `senderName`, `text` |
| `02BB` | Strings `text`, `senderName`; DWORDs `sender`, `type` |
| `02BC` | Strings `text`, `senderName`; DWORD `sender`; float `range`; DWORD `type` |
| `F746` | DWORD `character` |
| `F749` | DWORDs `owner`, `object`, `unknown1`, `unknown2`, `unknown3` |
| `F74A` | DWORD `object`; WORDs `unknown`, `unknown1` |
| `F751` | DWORD `sequence` |
| `F755` | DWORDs `object`, `effect`; float `speed` |
| `F7E0` | String `text`; DWORD `type` |

An offline x86 replay through the installed Adapter on 20 generated packets
(each message whole, and all but `01E2` and `F751` also short a field) matched
the native dump in names, VT, values and raw slices; stock rejected every short
packet.

## Quality deltas (#7047 batch 8)

Each starts with BYTE `sequence` (`VT_UI1`). `02CE` and `02D8` then put DWORD
`object` before `key`; the rest start with `key`, including `02D6`, whose schema
declares `key` then `object` (see below).

| Opcode | Fields after `sequence` |
|---|---|
| `02CD`, `02D1`, `02D9`, `02E1`, `02E9` | DWORDs `key`, `value` |
| `02CE`, `02D8` | DWORDs `object`, `key`, `value` |
| `02CF` | DWORD `key`; QWORD `value` (`VT_I8`) |
| `02D6` | DWORDs `key`, `object`; align; String `value` |
| `02DB` | DWORD `key`; Position0 `value` (DWORD `landcell`, floats `x`, `y`, `z`, `wQuat`, `xQuat`, `yQuat`, `zQuat`) |
| `02E3` | DWORD `key`; AttributeData `value` (DWORDs `raised`, `innate`, `xp`) |
| `02E7` | DWORD `key`; VitalData `value` (DWORDs `raised`, `unknown`, `xp`, `current`) |

`02D6` is the schema's exception: the wire sends the target object ID and then
the quality key ([quality-deltas.md](quality-deltas.md)), but the schema names
them `key`, `object`. Stock and native both follow the schema, so `key` holds the
wire's object ID and `object` holds the quality key; a stock dump of the fixture
packet read `key` = 1 and `object` = 0x80000100.

The schema's align follows `object`, so the three padding bytes join
`object`'s raw slice (seven bytes). A packet without that padding puts the
String's count in the wrong place; stock rejects it and native keeps it raw-only.

An offline x86 replay through the installed Adapter on 20 generated packets
(each message whole, and most also cut inside a field) matched the native dump
in names, VT, values and raw slices; stock rejected every cut packet.

## Position, model and motion messages (#7047 batch 9)

| Opcode | Fields |
|---|---|
| `F619` | DWORD `object`; Position `position`; DWORDs `unknown2`, `unknown3`, `unknown4`, `unknown5` |
| `F625` | DWORD `object`; ModelData `model`; WORDs `modelSequenceType`, `modelSequence` |
| `F748` | DWORD `object`; Position `position`; WORDs `logins`, `sequence`, `portals`, `adjustments` |
| `F74C` | motion, below |
| `F7DB` | the same layout as `F745` CreateObject: DWORD `object`; ModelData `model`, PhysicsData `physics`, GameData `game` |

ModelData is the structure `F745` already reads. The schema's Position structure
is DWORDs `flags`, `landcell`; floats `x`, `y`, `z`; then the quaternion floats
`wQuat` (0x08), `xQuat` (0x10), `yQuat` (0x20), `zQuat` (0x40), each present
when its bit is *clear* (the maskmap XORs `flags` with 0x78); then floats `dx`,
`dy`, `dz` when 0x01 is set and DWORD `unknown` when 0x02 is set. The structure
is named `position` and holds only the fields present.

`F74C` is DWORD `object`; WORDs `logins`, `sequence`, `index`, `activity`; BYTEs
`animation_type`, `type_flags`; WORD `stance`; then a switch on `animation_type`:

| `animation_type` | Fields |
|---|---|
| 0 | DWORD `flags`; WORD `stance2` (0x01), WORDs `animation_1` (0x02), `animation_2` (0x08), `animation_3` (0x20), floats `float_1` (0x04), `float_2` (0x10), `float_3` (0x40), in that order; vector `animations` of `(flags & 0xF80) >> 7` elements (WORDs `animation`, `sequence`; float `animation_speed`) |
| 6 | DWORDs `target`, `landblock`; floats `xOffset`, `yOffset`, `zOffset`; DWORD `flags_2`; floats `float_1`, `float_2`; DWORD `unknown_3`; floats `animation_speed`, `float_4`, `heading`; DWORD `unknown_value` |
| 7 | as 6 without `target` |
| 8 | DWORDs `target`, `unknown_value`, `flags_2`; floats `animation_speed`, `heading` |
| 9 | DWORD `flags_2`; floats `animation_speed`, `heading` |
| other | nothing |

Then an align, and DWORD `targetid` when `type_flags` has 0x01. The align
follows the switch, so its padding joins no field. Stock accepts a packet that
ends inside that padding when no `targetid` follows, and native does too; with
`targetid` it rejects one, and native keeps it raw-only. The schema's 0x02 mask
of `type_flags` declares no field: stock counts an empty field for it and throws
reading it, so native keeps a message with that bit raw-only. A vector count the
packet cannot hold is rejected on both.

An offline x86 replay through the installed Adapter on 40 generated packets
(every `F74C` case, each `type_flags` bit, the Position masks and each message
cut inside a field) matched the native dump in names, VT, values and raw slices;
the ten that stock rejected stay raw-only on native.

## Turbine chat, resource data and revisions (#7047 batch 10)

These complete the installed schema's inbound messages.

`F7DE` (declared both directions) is DWORDs `size`, `type`, `unknown1` ..
`unknown6`, `payload`, then a switch on `type`:

| `type` | Fields |
|---|---|
| 1 | DWORD `channel`; WStrings `senderName`, `text`; DWORDs `unknown01_1`, `sender`, `unknown01_2`, `unknown01_3` |
| 3 | DWORDs `unknown03_1`, `unknown03_2`, `unknown03_3`, `outChannel`; WString `outText`; DWORDs `unknown03_4`, `outSender`, `unknown03_5`, `unknown03_6` |
| 5 | DWORDs `unknown05_1` .. `unknown05_4` |
| other | nothing |

A WString is a one-byte character count, or two bytes giving
`((first & 0x7F) << 8) | second` when the first has 0x80 set, then that many
UTF-16 characters, with no padding: the DWORDs after it may be unaligned. The
value is `VT_BSTR`, and the raw slice spans the count and the characters.

`F7E2` is DWORDs `unknown1`, `type`, `unknown3`, `resource`, `version`; BYTE
`compression`; DWORDs `unknown4`, `dataSize`; then for compression 0 a vector
`data` of `dataSize - 4` BYTEs (`byte`), and for compression 1 DWORD `fileSize`
and a vector `data` of `dataSize - 8` BYTEs. Other compression values read
nothing more. The schema's `skip` subtracts from the count; stock rejects a
`dataSize` smaller than it, and native keeps that raw-only.

`F7E7` is DWORDs `size`, `revisionCount`, then a vector `revisions`, each DWORDs
`header_0150`, `header_014C`, `revision`, `portalCount`, a vector
`portalResources` of DWORD `resource`, DWORD `cellCount` and a vector
`cellResources` of DWORD `resource`.

An offline x86 replay through the installed Adapter on 26 generated packets
(each `F7DE` case, one- and two-byte WString counts, non-ASCII characters, each
compression, `dataSize` below the skip and each message cut inside a field)
matched the native dump in names, VT, values and raw slices; the ten that stock
rejected stay raw-only on native.
