# Decal typed outbound messages

The native Decal host's `IMessage` decodes an outbound (client to server)
message when the installed Decal 2.9.8.3 `messages.xml` declares it and a
published installed-plugin reader needs it (#7038). Plugins see these in
`ClientDispatch`; the installed SpellFilter receives only typed ones.
`TypedMessageFields::Parse` takes no direction: `F7B1` is client-only, as
`F7B0` is server-only.

## Game action header

`F7B1` has two root fields: DWORD `sequence` at offset 4 and DWORD `action` at
offset 8, both `VT_I4` with all 32 bits preserved, and `RawValue` their own
four bytes. The schema switches on `action` with 18 cases. An action without a
case, such as vendor buy `0x005F`, sell `0x0060`, or materialize `0x00A1`,
decodes as the header alone (`Count` 2), whatever bytes follow. Every case
is decoded; the sections below list them.

An offline x86 replay through the installed Adapter with
`MessageDirection.Outbound` returned `Count` 2 for `0x005F` with four extra
bytes and for a bare `0x00A1`, and rejected a packet ending inside `action`.

UtilityBelt [AutoVendor](https://gitlab.com/utilitybelt/utilitybelt/-/blob/master/UtilityBelt/Tools/AutoVendor.cs#L529-543)
reads `action` to reset its pyreal tracking on a vendor buy or sell.

`Decal.Adapter` parses a message itself, by its direction, and takes one it did not
make as inbound, where `F7B1` has no fields. So Echo Filter 2 and the managed
filters get an outbound message made by the adapter's own factory, as stock does
(`HostServices.h` `AdapterMessage`, #7500, #9597).

## PutItemInContainer

Action `0x0019` adds DWORDs `item`, `container`, and `slot` at offsets 12,
16, and 20, all `VT_I4`. The replay returned a high-bit `item`, the player as
`container`, and slot 2 unchanged, with `Count` 5, and ignored a byte after
`slot`. It rejected a packet ending inside `slot`; native keeps it raw-only.

UtilityBelt [Looter](https://gitlab.com/utilitybelt/utilitybelt/-/blob/master/UtilityBelt/Tools/Looter.cs#L262-272)
reads `action` and `item` to count its attempts to loot an item from the
container it is emptying.

## CastTargetedSpell

Action `0x004A` adds DWORDs `target` and `spell` at offsets 12 and 16, both
`VT_I4` with all 32 bits preserved. The replay returned a high-bit `target`
and spell 27 unchanged, and an all-ones `spell` as -1, with `Count` 4. It
rejected a packet ending inside `spell`; native keeps it raw-only.

UtilityBelt [VTankFellowHeals](https://gitlab.com/utilitybelt/utilitybelt/-/blob/master/UtilityBelt/Tools/VTankFellowHeals.cs#L249-251)
reads `action`, `target`, and `spell` to see which fellow VTank is healing.

## Other game actions

The remaining cases add their fields after `action`, at offset 12 onward:

| Action | Fields |
|---|---|
| 0x0005 | DWORDs `key`, `value` |
| 0x0010 | String `text` |
| 0x001A | DWORDs `item`, `slot` |
| 0x001B | DWORD `object` |
| 0x0036 | DWORD `object` |
| 0x0044 | DWORDs `vital`, `xp` |
| 0x0045 | DWORDs `attr`, `xp` |
| 0x0046 | DWORDs `skill`, `xp` |
| 0x0047 | DWORDs `skill`, `credits` |
| 0x0048 | DWORD `spell` |
| 0x00CD | DWORDs `target`, `item`, `unknown` |
| 0x019C | DWORDs `position`, `target`, `unknown3` |
| 0x019D | DWORD `position` |
| 0x01A1 | structure `options`: the CharacterOptionData of [PlayerDescription](player-description.md) |
| 0x01E3 | DWORDs `spell`, `position`, `spellbar` |
| 0x01E4 | DWORDs `spell`, `spellbar` |

DWORDs return `VT_I4` with all 32 bits preserved. `text` is the
[KillerNotification form](decal-server-chat.md#decal-typed-killernotification)
of String. `options` has the same names, types, and raw-only limits as
PlayerDescription's.

The outbound replay decoded each case from generated packets, with high-bit
and all-ones DWORDs, a Windows-1252 `text`, and `options` with the option
flags word, and rejected a packet ending inside the last DWORD of each. A
native dump of the same packets matched every field name, type, raw slice,
and structure offset. `text` without its final padding still decoded on
stock, but its `RawValue` threw; native keeps it raw-only, as for the other
packed strings.

No installed plugin with published source reads these actions. They are
typed so that one with a case never reads as a header-only view (#7038).
