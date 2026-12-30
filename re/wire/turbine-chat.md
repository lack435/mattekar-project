# Turbine Chat room transport

The retail client starts a separate chat component for room chat. The world
server provides the [room tracker](communication-events.md#room-tracker)
as a GameEvent. Chat data itself travels as a top-level message on queue 4.

## Network envelope

The outbound blob builder (`0x556F70`) writes the following little-endian
fields. The chat component supplies the payload.

| Offset | Field |
|---|---|
| 0 | u32 type, 0xF7DE |
| 4 | u32 size in bytes, with the counting convention below |
| 8 | payload bytes |

The retail writer counts only the payload, copies final partial words, and
adds no padding. The inbound messages observed on ACE carry the complete
message size, including the eight-byte header. The receiver (`0x411C20`)
forwards that word unchanged with a pointer to the bytes at offset 8. It
checks only for enough bytes to read the type. The core uses the captured
inbound counting convention and bounds all reads by actual bytes. GDLE counts
only the payload, inbound as outbound, here and in the body size below. An
envelope size equal to the bytes left is read that way, else as ACE's, and the
body size follows the envelope's convention. The core clears
the result on truncation or wrong type and ignores trailing bytes. The
envelope has no GameAction sequence.

## Room message payload

Addresses in this section are preferred virtual addresses in the 2015 chat
module. The header reader (`0x10001BD0`) reads seven u32 words. The first is
the message kind. A u32 body size and the body follow (`0x10001400`).
Neither the header nor the body adds padding. The outbound size is the body
byte count. In the inbound broadcasts and receipts captured on ACE this word
is eight greater than the available body size, matching the adjustment to
the outer size; on GDLE it is the body byte count. The broadcast reader uses
both declared bounds before decoding fields.

| Kind | Direction | Header words after kind | Body |
|---|---|---|---|
| 3 | Client to server | six words, `2, 1, 0, 0, 0, 0` for the room send | u32 request ID, u32 value 2, u32 value 2, u32 room ID, wide text, metadata blob |
| 1 | Server to client | u32 subtype 1, then five words kept verbatim | u32 room ID, wide sender name, wide text, metadata blob |
| 5 | Server to client | u32 subtype 1 on ACE, 2 on GDLE, then five words | u32 request ID, u32 value 2, u32 value 2, i32 result |

The room-send body is serialized at `0x100039A0`. The first body word is
the chat request ID, separate from GameAction sequencing. The chat component
uses the second and third words as room-send discriminators. The caller
supplies the request ID, room ID and text. The room broadcast body is decoded
at `0x10001FA0` and forwarded to the display callback at `0x100024E0`.
The kind 5 receipt has a 16-byte body. ACE's observed outer size is 56 and
body size is 24, using the same inbound size convention as broadcasts. Match
the receipt by the request ID from kind 3. ACE uses subtype 1 in the receipt
header for this by-ID request, while the two selectors in its body stay 2.

Wide text is an unsigned compact code-unit count (`0x100015A0`), then that many
little-endian UTF-16 code units (`0x10001B00`). It has no terminator or padding.
The writer stops at the first NUL in its input
(`0x100035B0`). The reader adds a terminator locally.

| Count | Count bytes in wire order |
|---|---|
| 0 through 0x7F | count |
| 0x80 through 0x3FFF | `0x80 OR (count >> 8)`, low byte |
| 0x4000 through 0x3FFFFFFF | `0xC0 OR (count >> 24)`, bits 16-23, low u16 in little-endian |

The metadata blob is a u32 byte count followed by exactly that many bytes.
The world client's `TurbineChatBlob::GetBlob` (`0x5CE950`) supplies a
12-byte blob with the sender's character ID
(`TurbineChatBlob::SetTargetID`, `0x51C6F0`), result and chat type as three
consecutive u32 words. The display callback (`0x58B3C0`) gets the name, text
and metadata separately. The codec retains the whole blob.

## Discovery and eligibility

[ChatRoomTracker](first-light-messages.md#chatroomtracker-0x0295) supplies
a replacement table of ten room IDs. Retail
`ClientCommunicationSystem::Handle_Communication_Recv_ChatRoomTracker`
(`0x56F2A0`) installs the whole table before updating target selection.
Look up IDs in the current character's table at send time. Reset the table
when that character or its session changes. A zero ID leaves that route
unavailable.

The public room IDs can remain populated when a character stops listening.
The retail command handlers (`0x57F8B0` through `0x57FC30`) pass the room
ID, chat type, text and a listening or eligibility flag to `SendTurbineChat`
(`0x57E820`). That function checks that room transport is active, the
room ID is nonzero and the flag is set before taking the send path.

| Route | Room ID from tracker | Metadata chat type | Eligibility in the retail handler |
|---|---|---:|---|
| Allegiance | Allegiance | 1 | Listen to Allegiance and a nonzero allegiance room |
| General | General | 2 | Listen to General |
| Trade | Trade | 3 | Listen to Trade |
| LFG | Looking for group | 4 | Listen to LFG |
| Roleplay | Roleplay | 5 | Listen to Roleplay |
| Society | Society (the character's faction room) | 6 | Listen to Society and a nonzero society room |
| Olthoi | Olthoi | 10 | Olthoi player |

The refusals, in retail's order: no text is error `0x26`; an Allegiance room
ID of zero is `0x414` "You are not in an allegiance!"; another room ID of
zero, or no transport, is "Turbine chat is not available."; a clear flag is
`0x551` "You are not listening to the %s channel!". The handlers rejoin the
command's words with single spaces.

The receive route and its display category are separate. Stock publishes ordinary Allegiance room speech
as chat type `0x12` for both a self echo and a peer's speech. The speaker link and `[Allegiance]` prefix
are present in both cases. Stock's Trade room publishes `0x1C`.

The formatter (`0x5CE730`) finds the room by its ID alone, in tracker order, and ignores the chat type in the
metadata. It writes `[Room] Name says, "text"`. The categories are `0x12` for Allegiance and Olthoi, `0x1B` to `0x1E`
for General, Trade, LFG and Roleplay, and `0x20` for Society, Celestial Hand, Eldrytch Web and Radiant Blood. Before
it, the callback (`0x58B3C0`) drops text of more than 255 characters, with a line feed or with a `<tell:` tag in any
case (`0x56FB20`); the send path applies the same check. Mattekar sends longer room text, so it only drops the last two.

`StartupTurbineChatSystem` (`0x57FCC0`) registers `/a`, `/guild` and
`/gu` with `DoTurbineChat_Allegiance` (`0x57F8B0`). A hosted Allegiance
talk-focus send uses that room route. Preserve the separate explicit
`/allegiance` command surface for allegiance administration. With no
allegiance room, the live `/a` handler posted code `0x0414` and sent no
room request.

The retained player-option masks are `0x40000000` in word 1 for Allegiance
and `0x00000100`, `0x00000200`, `0x00000400`, `0x00000800`, `0x00080000`
in word 2 for General, Trade, LFG, Roleplay and Society. In a
`SetSingleCharacterOption` action (`0x0005`), their option IDs are
`0x1B`, `0x23`, `0x24`, `0x25`, `0x26` and `0x2E`, respectively.

ACE sends the room tracker during world entry and republishes it on chat
join/leave notices and allegiance changes. The options update flow sets
the listening option before sending the notice and tracker. The notices
are `WeenieErrorWithString` (`0x028B`), with codes `0x051B` (entered) and
`0x051C` (left) and a channel name. A tracker with the same numeric public
IDs can follow either notice. The sender uses its current character options
alongside the table. The Allegiance slot uses the server's allegiance object
ID and goes to zero when membership is lost. Society points to the member's
own faction room. The other faction slots are room IDs independent of that
character's eligibility.

From a generated account outside an allegiance or society, ACE sent
`[0, 2, 3, 4, 5, 10, 0, 7, 8, 9]` in tracker order on queue 9. General,
Trade and LFG sent kind 3 on queue 4 with request IDs 1, 2 and 3. Each send
used the generated player's object ID, a zero result field and its route's
chat type in the metadata. Each was followed by a kind 1 self broadcast and
a kind 5 receipt for the same request ID. Room request IDs are independent
of the GameAction sequence. In the same fixture, Roleplay and Olthoi had
nonzero rooms but a false eligibility flag and posted local code `0x0551`.
Society had no room. None of those three attempts sent a kind 3 request.

The retail commands `/join roleplay` and `/leave roleplay` sent action
`0x0005` on queue 3 with the two body words `[0x26, 1]` and `[0x26, 0]`.
ACE returned the corresponding entered or left notice and then the same
room table on queue 9. Between those changes, a Roleplay send used room 5
and metadata chat type 5, and ACE returned the broadcast and receipt.

## Receipt and refusal

A receipt completes the transport request. Display chat lines from the
broadcast, including the sender's own line. ACE can send a zero-result
receipt on a policy refusal, and can optionally echo a refused send to its
sender. Neither proves delivery to other players. Treat a result with the
HRESULT failure bit set as a transport refusal. Ignore unmatched receipts
and clear pending requests when the world session ends.

ACE can report a gated send with a transient message (`0x02EB`), system
chat, or a Weenie error. The relevant paths include account age, play time,
level, disabled rooms, gagging and missing society membership. The server
may return without a receipt for disabled transport, allegiance filtering,
or an ineligible Olthoi or allegiance send. Preserve the text the server
supplies and let a silent request expire without automatically repeating the
message. A local membership refusal stays out of the outgoing room path.

ACE interoperability sources at revision `7005415800dfed5e76d775f504c8691fe80c1779`
include [room tracker publication](https://github.com/ACEmulator/ACE/blob/7005415800dfed5e76d775f504c8691fe80c1779/Source/ACE.Server/WorldObjects/Player_Networking.cs),
[option changes](https://github.com/ACEmulator/ACE/blob/7005415800dfed5e76d775f504c8691fe80c1779/Source/ACE.Server/Network/GameAction/Actions/GameActionSetSingleCharacterOption.cs),
[send handling](https://github.com/ACEmulator/ACE/blob/7005415800dfed5e76d775f504c8691fe80c1779/Source/ACE.Server/Network/Handlers/TurbineChatHandler.cs),
and the [broadcast and receipt writer](https://github.com/ACEmulator/ACE/blob/7005415800dfed5e76d775f504c8691fe80c1779/Source/ACE.Server/Network/GameMessages/Messages/GameMessageTurbineChat.cs).
