# Messages received during first light

All numeric fields are little-endian. Offsets in the tables are relative to the
type word consumed by the receiving routine. There are no presence flags or
alignment bytes.

CreatePlayer goes directly to SmartBox. The other three types go through the
UI dispatcher, which may receive them bare or after the 12-byte ordering
header (u32 0xF7B0, u32 object ID, u32 sequence, WOrderHdr::UnPack at
0x6B19B0). The core preserves that header when present. In the wrapped form,
add 12 to each offset in the corresponding table.

## CreatePlayer (0xF746)

ACSmartBox::DispatchSmartBoxEvent (0x55A210) routes the top-level type to
CM_Physics::DispatchSB_CreatePlayer (0x6AD950).

| Offset | Type | Field |
|---|---|---|
| 0 | u32 | Type 0xF746 |
| 4 | u32 | Player object ID |

The receive routine loads the ID at a fixed offset and passes it to
SmartBox::HandleCreatePlayer (0x4551B0), which uses it to identify the local
player and allow queued physics messages to run. This message carries no
object description. Retail leaves length validation to its caller. The core
requires all eight bytes and leaves the decision to apply the ID to the caller.

## PrivateUpdateInt (0x02CD)

CM_Qualities::DispatchUI_PrivateUpdateInt (0x6AF960) passes three values to
ClientObjMaintSystem::Handle_Qualities_PrivateUpdateInt (0x559C10).

| Offset | Type | Field |
|---|---|---|
| 0 | u32 | Type 0x02CD |
| 4 | u8 | Quality update sequence |
| 5 | u32 | Integer quality key |
| 9 | i32 | New value |

The key and value are unaligned. There is no target ID in the body: the
retail handler resolves the current player from SmartBox. The dispatch routine
reads the fields without checking the byte count. The core requires all
13 bytes of the bare form.

## CharacterTitleTable (0x0029)

CM_Social::DispatchUI_CharacterTitleTable (0x6A6CB0) calls
CharacterTitleTable::UnPack (0x5C7E70), which delegates to the packed u32 list
reader (0x48C7F0).

| Offset | Type | Field |
|---|---|---|
| 0 | u32 | Type 0x0029 |
| 4 | u32 | Wire version |
| 8 | u32 | Display title ID |
| 12 | u32 | Number of title IDs |
| 16 | u32 per entry | Title IDs in wire order |

The retail writer emits version 1 (0x5C7E20). The reader skips the word without
validating or storing it. The outer reader also passes the list reader the
original available size before the eight-byte version/title prefix and ignores
the list reader's return. The core preserves the version and verifies the count
against the actual remaining bytes. Zero IDs in the list and empty lists are
representable. No ordering or uniqueness constraint is imposed by the unpacker.

## ChatRoomTracker (0x0295)

CM_Communication::DispatchUI_Recv_ChatRoomTracker (0x6A4DD0) passes the 40-byte
body to ChatRoomTracker::UnPack (0x5CE640), whose size routine (0x527AE0)
returns 40. The handler uses that table to track the player's chat rooms.

| Offset | Type | Field |
|---|---|---|
| 0 | u32 | Type 0x0295 |
| 4 | u32 | Allegiance room ID |
| 8 | u32 | General room ID |
| 12 | u32 | Trade room ID |
| 16 | u32 | Looking for group room ID |
| 20 | u32 | Roleplay room ID |
| 24 | u32 | Olthoi room ID |
| 28 | u32 | Society room ID |
| 32 | u32 | Celestial Hand room ID |
| 36 | u32 | Eldrytch Web room ID |
| 40 | u32 | Radiant Blood room ID |

Retail reads all ten words unconditionally once its size check succeeds. It
does not normalize zero room IDs. Although the dispatcher ignores the unpack
return, the core rejects a truncated body.

All four core decoders clear their result on a wrong type or truncation and
ignore bytes after the documented layout.
