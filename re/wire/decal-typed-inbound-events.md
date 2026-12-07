# Decal typed inbound game events

The native Decal host's `IMessage` decodes an `F7B0` game event when the
installed Decal 2.9.8.3 `messages.xml` declares it. The root starts with DWORDs
`character`, `sequence`, and `event`, then the event's schema fields in order.
Every event the installed schema declares is now typed (#7047). An event
outside the schema stays raw-only, and a raw-only event never reaches an
installed native filter, which reads fields without checking.

Conventions, all checked against an offline x86 replay through the installed
Adapter on generated packets (native-vs-stock dump of names, VT, values, raw
slices, and struct offsets; 0 mismatches):

- DWORD returns `VT_I4`, WORD `VT_I2`, BYTE `VT_UI1`, QWORD `VT_I8`, float
  `VT_R4`, double `VT_R8`, and String `VT_BSTR` (the
  [packed form](decal-typed-top-level.md)).
- A vector is a struct of index-named element structs. An empty vector is an
  empty struct at its offset.
- An align directly after a field joins that field's raw slice.
- A packet that ends inside any field, or a vector count the remaining bytes
  cannot hold, stays raw-only. Stock rejects the same packets.

The installed SpellFilter reads only `event` from these events. Other installed
readers (VTank, VVS) are closed source, so they get the full schema.

## Login events (batch 1)

| Event | Name | Fields |
|---|---|---|
| `0x0020` | AllegianceUpdate | DWORDs `unknown0`, `allegianceSize`, `followers`; WORDs `recordCount`, `unknown1`; DWORDs `unknown2`, `unknown2a`, `unknown3`..`unknown13`; float `unknown14`; DWORDs `unknown15`, `unknown16`, `unknown16a`; String `allegianceName`; DWORDs `unknown16c`, `unknown16d`; DWORD `unknown17` only when `recordCount` is 0; vector `records` |
| `0x0021` | FriendsListUpdate | DWORD `friendsCount`; vector `friends`; DWORD `type` |
| `0x0029` | CharacterTitle | DWORDs `unknown`, `current`, `count`; vector `titles` of DWORD `title` |
| `0x002B` | SetTitle | DWORDs `title`, `active` |
| `0x01C8` | (unnamed) | DWORD `unknown` |
| `0x01CB` | (unnamed) | DWORD `unknown` |
| `0x01F4` | SquelchList | DWORD `unknown1`; WORDs `squelchCount`, `squelchUnknown`; vector `users`; DWORD `filterMaskCount`; vector `filterMasks` of DWORD `filterMask`; DWORDs `unknown2`, `unknown3` |
| `0x0276` | (unnamed) | DWORDs `unknown`, `number` |
| `0x027A` | AllegianceLoginNotification | DWORDs `member`, `logon` |
| `0x0295` | ChannelsUpdate | DWORDs `allegiance`, `general`, `trade`, `lfg`, `roleplay` |

An allegiance record is DWORDs `treeParent`, `character`, `pendingXP`; QWORD
`exp`; BYTEs `gender`, `race`, `rank` (the align to four joins `rank`, so its
`RawValue` is two bytes); DWORD `online`; WORDs `loyalty`, `leadership`; double
`unknown`; String `name`.

A friend is DWORDs `friend`, `online`, `unknown1`; String `name`; DWORD
`outFriendsCount` and vector `outFriends` of DWORD `outFriend`; DWORD
`inFriendsCount` and vector `inFriends` of DWORD `inFriend`.

A squelched user is DWORD `user`; DWORD `squelchMaskCount` and vector
`squelchMasks` of DWORD `squelchMask`; String `name`; DWORD `account`.

Replay cases: titles with three and zero entries and one short a title;
allegiance with zero records (`unknown17` present) and two records, and one cut
inside the second record; friends with nested out and in lists and none;
squelch with one user and with none; and each DWORD-only event.

## Fellowship and enchantment events (batch 2)

A field whose schema type is a structure is a struct named after the field, so
a fellow sits at `fellows.<i>.fellow` and an enchantment at `enchantment`.

| Event | Name | Fields |
|---|---|---|
| `0x00A3` | FellowshipQuit | DWORD `fellow` |
| `0x00A4` | FellowshipDismiss | DWORD `fellow` |
| `0x02BE` | FellowshipFullUpdate | WORDs `fellowCount`, `fellowUnknown`; vector `fellows` of FellowInfo `fellow`; String `name`; DWORDs `leader`, `unknown1`, `shareXP`, `open`, `unknown2`, `unknown3`, `unknown4` |
| `0x02C0` | FellowshipUpdateFellow | FellowInfo `fellow`; DWORD `unknown` |
| `0x02C2` | AddEnchantment | Enchantment `enchantment` |
| `0x02C3` | RemoveEnchantment | WORDs `spell`, `layer` |
| `0x02C5` | RemoveMultipleEnchantments | DWORD `count`; vector `enchantments` of WORDs `spell`, `layer` |
| `0x02C7` | DispelEnchantment | WORDs `spell`, `layer` |
| `0x02C8` | DispelMultipleEnchantments | DWORD `count`; vector `enchantments` of WORDs `spell`, `layer` |

The schema's FellowshipFullUpdate tail is seven DWORDs after `name`. The wire
([our reader](../../ue/Plugins/AcBridge/Source/AcClientCore/Private/AcCore/AcSocialMessages.cpp))
carries five DWORDs and then a departed-member table: WORD count, WORD buckets,
and eight bytes per member. Native follows the schema as stock does. A real
update with no departed members is four bytes short of the schema, so stock
rejects it and native keeps it raw-only. With one or more departed members,
stock reads the table header as `unknown3` and the first member's ID as
`unknown4`, and native gives the same values.

FellowInfo is DWORDs `fellow`, `unknown1`, `unknown2`, `level`, `maxHealth`,
`maxStam`, `maxMana`, `curHealth`, `curStam`, `curMana`, `shareLoot`, then
String `name`.

Enchantment is WORDs `spell`, `layer`, `family`, `unknown0`; DWORD
`difficulty`; doubles `elapsedTime`, `duration`; DWORDs `caster`, `unknown1`,
`unknown2`; double `startTime`; DWORDs `flags`, `key`; float `value`; DWORD
`unknown3`. The schema's fixed 64-byte form is followed as stock follows it.

Replay cases: a two-fellow and an empty fellowship, and one cut inside the
second fellow; wire-shaped updates with no and with one departed member; a fellow update with and without its trailing DWORD; an
enchantment whole and two bytes short; the removal and dispel lists with two,
zero, one all-ones, and three-of-two entries; and each single-field event.

## Combat text and simple events (batch 3)

| Event | Name | Fields |
|---|---|---|
| `0x0004` | PopupString | String `text` |
| `0x01A7` | (unnamed) | DWORD `number` |
| `0x01B1` | AttackerNotification | String `target`; DWORD `type`; double `severity`; DWORDs `damage`, `critical`, `unknown` |
| `0x01B2` | DefenderNotification | String `attacker`; DWORD `type`; double `severity`; DWORDs `damage`, `location`, `critical`, `unknown` |
| `0x01B3` | EvasionAttackerNotification | String `target` |
| `0x01B4` | EvasionDefenderNotification | String `attacker` |
| `0x0264` | (item mana) | DWORD `item`; float `mana`; DWORD `show` |
| `0x02C9` | (unnamed) | float `severity` |
| `0x02CA` | (unnamed) | float `severity` |
| `0x02EB` | TransientString | String `text` |

Where the wire carries more than the schema (a wider attack-conditions word
after `unknown`), stock ignores the rest and native does the same. A String
whose length word does not fit the packet is rejected by stock and stays
raw-only natively.

Replay cases: each event whole; an attacker notification with four extra bytes
and one short a field; an empty and a cut name; a mana event short a field; an
all-ones DWORD; and `0x02EB` with a fitting and an oversized length.

## Trade and item events (batch 4)

All DWORDs, `VT_I4` with all 32 bits preserved.

| Event | Name | Fields |
|---|---|---|
| `0x0023` | WearItem | `item`, `slot` |
| `0x0052` | CloseGroundContainer | `object` |
| `0x019A` | (unnamed) | `item` |
| `0x01FD` | RegisterTrade | `trader`, `tradee`, `unknown1`, `unknown2` |
| `0x01FF` | CloseTrade | `reason` |
| `0x0200` | AddToTrade | `item`, `side`, `unknown1` |
| `0x0202` | AcceptTrade | `trader` |
| `0x0203` | DeclineTrade | `trader` |
| `0x0205` | ResetTrade | `trader` |
| `0x0207` | TradeFailure | `item`, `reason` |

Replay cases: each event, an all-ones DWORD, two packets short a field, and one
with a trailing DWORD (ignored).

## Vendor, book and text events (batch 5)

| Event | Name | Fields |
|---|---|---|
| `0x0062` | ApproachVendor | DWORDs `merchant`, `buyCategories`, `unknown1`, `buyValue`, `unknown2`; floats `buyRate`, `sellRate`; DWORDs `unknown3`, `unknown4`; String `currency`; DWORD `itemCount`; vector `items` of WORDs `count`, `flags`, DWORD `object`, GameData `game` |
| `0x00B4` | BookData | DWORDs `object`, `totalPages`, `contentsPages`, `unknown1`, `usedPages`; vector `pages`; String `comment`; DWORD `commentAuthor`; String `commentAuthorName` |
| `0x00B8` | BookPageData | DWORDs `object`, `page`, `author`; Strings `authorName`, `zoneAccount`; DWORDs `unknown3`, `unknown1`, `unknown2`; String `text` |
| `0x0147` | (channel text) | DWORD `type`; Strings `senderName`, `text` |
| `0x01AC` | (unnamed) | String `text` |
| `0x01C3` | (character age) | Strings `unknown`, `age` |
| `0x028A` | WeenieError | DWORD `type` |
| `0x028B` | WeenieErrorWithString | DWORD `type`; String `text` |

A book page is DWORD `author`; Strings `authorName`, `zoneAccount`; WORDs
`unknown1`, `unknown2`; DWORDs `unknown3`, `unknown4`.

A vendor item's `game` is the same GameData structure CreateObject carries
([CreateObject](decal-typed-top-level.md#createobject)), read by the same code,
masked fields and final align included.

Replay cases: a two-page and an empty book and one cut after a page; a page
whole and without its text; each text event; an error with and without its
string; and a two-item vendor list (one item with a masked `value`), an empty
one, and one short an item. Stock rejects every cut packet.

## Housing events (batch 6)

| Event | Name | Fields |
|---|---|---|
| `0x021D` | HouseProfile | DWORDs `object`, `dwellingID`, `owner`, `unknown1`, `levelReq`, `unknown2`, `rankReq`, `unknown3`, `unknown4`, `dwellingType`; String `ownerName`; DWORD `purchaseCount`; vector `purchaseItems`; DWORD `maintenanceCount`; vector `maintenanceItems` |
| `0x0225` | HouseData | DWORDs `purchaseDate`, `maintenanceDate`, `dwellingType`, `unknown1`; the same two vectors; Position0 `position` |
| `0x0257` | HouseGuestList | DWORDs `unknown`, `public`, `monarch`; WORDs `guestCount`, `guestLimit`; vector `guestList` of DWORDs `guest`, `access` and String `guestName` |
| `0x0271` | AvailableHouses | DWORDs `dwellingType`, `landcellCount`; vector `landcells` of DWORD `landcell`; DWORD `availableCount` |

Each purchase or maintenance element holds a DwellingItem named `item`: DWORDs
`quantityRequired`, `quantityPaid`, `type`; Strings `name`, `pluralName`.
Position0 is DWORD `landcell` and floats `x`, `y`, `z`, `wQuat`, `xQuat`,
`yQuat`, `zQuat`.

Replay cases: each event with entries, empty, and cut (a missing item, float,
guest, or trailing count), which stock rejects.
