# Pre-world and login messages

These layouts begin at the first u32 of a complete, little-endian game message.
The addresses below refer to the 2015 retail executable. The core requires all
fields of the selected layout, including alignment bytes, ignores trailing bytes
and clears the result on failure. See [physics-messages.md](physics-messages.md)
for the GameEvent and GameAction envelopes.

## Packed text

`AC1Legacy::PStringBase<char>::UnPack` (VA `0x4FD460`) reads a u16 byte count.
A count of 0xFFFF selects a following u32 byte count instead. The counted bytes
then follow, and the cursor advances to the next four-byte boundary in the
message. A zero count is valid and still has alignment bytes. Retail accepts one
counted terminal NUL and discards it. The core also removes exactly one final
NUL and otherwise keeps the narrow bytes, including embedded NULs, as received.
Padding may contain any byte. Retail checks the count and text but advances over
padding without checking it.

## 0xF658 CharacterList

`UIQueueManager::ProcessNetBlobData` (VA `0x55BCD0`, case at `0x55D685`)
calls `CPlayerSystem::Handle_Login_CharacterSet` (VA `0x560440`) with the cursor
after the opcode. `CharacterSet::UnPack` (VA `0x4FEDC0`) reads:

| Order | Type | Field |
|---:|---|---|
| 1 | u32 | opcode 0xF658 |
| 2 | u32 | set status |
| 3 | u32 | active character count |
| 4 | CharacterIdentity[] | active characters in slot order |
| 5 | u32 | deleted character count |
| 6 | CharacterIdentity[] | deleted characters in slot order |
| 7 | i32 | allowed character count (wire value) |
| 8 | packed text | account name |
| 9 | u32 | use Turbine Chat |
| 10 | u32 | has Throne of Destiny (wire value) |

`CharacterIdentity::UnPack` (VA `0x4FF300`) consists of u32 character ID,
packed name and u32 seconds greyed out. It rounds the final cursor to four
bytes, which is already true after the aligned name and the final word.

Retail reads the list counts as signed loop bounds. The core rejects impossible
counts before allocating. Retail can publish a partial list and applies -1
allowed characters as 20 in its handler. It also forces the player's local
Throne of Destiny flag true regardless of the wire word (the separate
CharacterSet still carries the wire field). The decoder preserves both raw
words and leaves policy to the caller. The account record packs just its name.

## Fixed character and enter-world messages

All offsets below follow the opcode at byte 0. The selection handshake begins
with the client's request for readiness. Once the server acknowledges it, the
client sends the character ID and account name.

| Opcode | Direction | Payload | Retail routine (VA) |
|---|---|---|---|
| 0xF659 CharacterError | server to client | u32 error at +4 | UI dispatch at `0x55D633`, player handler `0x55E2F0` |
| 0xF7C8 EnterWorldRequest | client to server | none | `Proto_UI::SendEnterWorldRequest` `0x5475C0` |
| 0xF7DF EnterGameServerReady | server to client | none | `CM_Character::DispatchUI_EnterGame_ServerReady` `0x6A1C70` |
| 0xF657 EnterWorld | client to server | u32 character ID at +4, packed account name at +8 | `Proto_UI::SendEnterWorld` `0x547780` |
| 0xF655 CharacterDeleteResponse | server to client | none | UI dispatch at `0x55D657`, player handler `0x55E310` |
| 0xF7D9 RestoreCharacter | client to server | u32 character ID, packed empty old name, packed empty new name | `CPlayerSystem::RestoreCharacter` `0x55E480`, writer `0x5478B0` |
| 0xF643 CharacterCreateResponse | server to client | u32 verification result at +4, CharacterIdentity at +8 only for result 1 | UI dispatch at `0x55D61A`, player handler `0x55F620` |
| 0xF7B1 / 0xA1 LoginComplete | client to server | GameAction envelope with action 0xA1, no action payload | `CM_Character::Event_LoginCompleteNotification` `0x6A22A0` |

The delete acknowledgment uses the same opcode as the client delete request
(`0x5476F0`, account name then slot). The response parser is for server traffic.
Retail uses the pending deletion in local state to resolve the affected avatar.
The create response's success identity uses the same layout as a list entry.
Retail can attempt to publish it on one path even after identity unpack
fails. The core requires the identity whenever the result is 1. Other result
codes have no identity; the core preserves the code even if retail has no case
for it. LoginComplete carries the normal action sequence at +4.

### CharacterError presentation

The installed client's `gmUIFlow::RecvNotice_CharacterError` at `0x47ABC0`
selects the localized notice from a 24-entry jump table at `0x47AD38`.
Read-only live disassembly verified the selector and its token pointers:

- Every token is in the string table of key `0x10000002`, set once at `0x47ABD2`.
- The value the selector keeps beside each token is the UI mode the flow then enters with the text, as
  `gmUIFlow` registers them: `0x10000002` (`gmDisconnectedUI`) for errors 1, 3, 4, 8 to 10, 14, 21 and 24, and
  `0x1000000A` (`gmCharacterManagementUI`, the character list) for 5, 6, 11 to 13, 15 to 20 and 23.
- Errors 2, 7, 22 and out-of-range values reach the default branch without
  a stock notice. Do not infer a server meaning from that default.

On ACE, a second login using the same generated account produced `0xF659`
error 1, including on the first connection. Stock displayed its specific
account-in-use notice. Native resolves the same player's DAT token
(`ID_CHAR_ERROR_LOGON`) and retains the resulting text through connection
teardown. The lookup follows the UI table enum map and bounded string-table
redirects, as creation-name refusals do. Missing DAT rows and unrecognized
codes use an authored fallback; this changes presentation, not the existing
native close classification or the active-world session-ended path.

### Return to character selection

The client sends `0xF653` and the current u32 character ID on login queue 4
(`Proto_UI::LogOffCharacter`, `0x5475E0`). The server's `0xF653` confirmation
has no payload (`CPlayerSystem::ExecuteLogOff`, `0x55E4A0`). Retail clears
the character and initial LoginComplete latch, retains the login connection,
and resets the game-action counter (`ClientNet::ExitWorldDisconnect`,
`0x5429E0`). A direct transport close ends the login separately.

In a hidden stock client on ACE, the confirmation and refreshed `0xF658`
arrived together six seconds after the logout request. The roster selected
the character that just logged off. Re-entering sent `0xF7C8` then `0xF657`.
The process, UDP socket, packet sender ID and iteration were unchanged, and
the transport sequence continued increasing without another transport logon.
This is distinct from the First Light test driver's terminal disconnect.

The rendered stock client's ordinary Quit Desktop route sends the same request.
On ACE its bodyless confirmation and refreshed roster arrived on queue 9 after
six seconds, followed by an outbound `0xF653` with character ID zero. Native
records the server confirmation before ending its transport on terminal Quit,
just as it does when returning to the roster. A disconnect without that
confirmation remains an unconfirmed character logoff.

### Native character deletion

`Proto_UI::SendDeleteCharacter` (`0x5476F0`) sends opcode `0xF655`, the
packed account name, then a signed 32-bit zero-based slot on the login queue
(4). The slot indexes the active CharacterSet array, including greyed entries;
entries in the separate deleted array do not consume an active slot. The
request has no character ID or confirmation name on the wire.

Native admission requires a current character-list phase, the exact displayed
name, the current nonzero native session epoch, a fresh roster generation,
and an active, non-greyed identity. Resolve
the slot from that identity, then check the same roster generation again on
the transport thread before sending. Creation, deletion and world entry are
mutually exclusive while a request is pending. A changed roster before send
rejects the request; it never silently selects a different slot.

The empty server `0xF655` acknowledgment confirms only the one pending
deletion. Retail's handler (`0x55E310`) clears the saved active slot and
publishes its CharacterSet. Native removes the saved identity only after that
acknowledgment; a server character-list message replaces the local roster.
Do not invent a grey-out duration or rewrite another identity. Server-side
soft-delete/recovery state is read from subsequent lists, including after a
reconnect. A character error leaves the roster intact and follows the normal
session close/reconnect path. A timeout or uncertain
send result requires reconnecting before another mutation or entry; no
automatic resend is permitted. A late acknowledgment can settle that unknown
outcome, and an unsolicited acknowledgment cannot delete anything.

This follows the request packer, active-slot lookup and acknowledgment handler;
the server remains authoritative for durable deletion.

### Character restore

Stock's roster swaps Delete for Restore when the selected active slot has a
nonzero greyed-out word. Restore (`0x1000039E`, call at `0x4EE36B`) sends
`0xF7D9` on control queue 2. The ordinary lobby passes two empty packed
strings, for a 16-byte request.

In a generated-account delete/restore on ACE, the delete acknowledgment was
followed by a `0xF658` roster with the character in the active array and greyed
word 1. The restore request received `0xF643` on queue 9, result 1, with the
same character ID and greyed word 0. The restored character entered the
world. The server did not send a second `0xF658` for that restore. This shares
the creation result format, so native correlates the response with the one
pending roster mutation and restores only the requested identity.

## World info, MOTD and FriendsUpdate

| Opcode | Payload | Retail routine (VA) |
|---|---|---|
| 0xF7E1 WorldInfo | u32 wire word at +4, u32 wire word at +8, packed world name at +12 | `CM_Login::DispatchUI_WorldInfo` `0x6AE7C0` |
| 0xF7E0 TextboxString (MOTD) | packed text at +4, then u32 chat type | `CM_Communication::DispatchUI_TextboxString` `0x6A5E90` |
| 0xF630 legacy string notice | packed text at +4 | UI dispatch at `0x55D5AC` |

The world-name handler at `0x564F40` discards both leading words. The core
preserves them as wire fields. The textbox is an ordinary chat-text message
used for the MOTD, with a channel/type even when sent during login. The
0xF630 branch unpacks the string and passes it to a no-op leaf in this build
(`0x509420`, just `ret 4`); the decoder preserves the wire text.

FriendsUpdate is event 0x21, usually in a GameEvent envelope (0xF7B0).
`UIQueueManager::HandleOrderingForBlob` (VA `0x55DEE0`) also dispatches
unwrapped events, so the full message may instead begin with u32 0x21. In
either form, `CM_Social::DispatchUI_FriendsUpdate` (VA `0x6A6D30`) reads:

| Order after event type | Type | Field |
|---:|---|---|
| 1 | u32 | friend count |
| 2 | FriendData[] | friends in wire order |
| 3 | u32 | update type |

`PList<FriendData>::UnPack` (`0x48D010`) and `FriendData::UnPack` (`0x5BAE60`)
read a friend as u32 character ID, u32 online, u32 appear-offline, packed
name, list of friend IDs and list of friend-of IDs. Each ID list is a u32
count followed by that many u32s (`PList<unsigned long>::UnPack`, `0x48C7F0`).
Retail passes the original remaining size to nested readers and ignores some
unpack failures. The core uses the actual remaining bytes for every field.

## DAT download negotiation (DDD)

`CLCache::UseTime` (VA `0x4FCBE0`) consumes the opcode before dispatch, so the
serializers omit the type while reading and emit it while writing. The table
below includes the opcode at +0 for every complete message. The archive's
alignment helper (`0x40AD10`) aligns eight-byte fields to four bytes, like
other dwords. The high dword of each u64 DAT file stamp is its DAT file type.

| Opcode | Direction | Payload after the opcode | Retail routine (VA) |
|---|---|---|---|
| 0xF7E4 Error | server to client | u32 data type, u32 data ID, u32 error | `DDD_ErrorMessage::Serialize` `0x4F8A70` |
| 0xF7E5 Interrogation | server to client | u32 server region, u32 name-rule language, u32 product ID, u32 count and that many u32 supported-language values | `DDD_InterrogationMessage::Serialize` `0x4F9190`, u32 list `0x42FC00` |
| 0xF7E6 InterrogationResponse | client to server | u32 client language, two tagged iteration lists, u32 final wire word | `DDD_InterrogationResponseMessage::Serialize` `0x4FA2A0` |
| 0xF7E7 BeginDDD | server to client | u32 expected data bytes, u32 missing-iteration count, missing-iteration entries | `DDD_BeginDDDMessage::Serialize` `0x4FA6E0` |
| 0xF7EA EndDDD | both | none | `CLCache::OnEndDDD` `0x4FB450` |
| 0xF7EB DDD status notice | server to client | none | dispatch at `0x4FCE38`, `FakeMessageData::Serialize` `0x4F8310` |

Retail loads the high-resolution DAT if the incoming product ID has bit
0x04 set. The handler (`0x4FAF80`) copies its local
language to the response, adds the installed DAT iteration lists to the
first list and leaves the second list and final word zero. The serializer
still carries all of them. The core names the second list and final word
as wire fields since their purpose is not established by this producer.

### Tagged iteration lists in InterrogationResponse

`CAllIterationList::Serialize` (`0x6790F0`) reads a u32 count of tagged
lists. Each tag (`0x678CD0`) is a u64 file stamp followed by a mostly
consecutive integer set (`0x671040`):

| Order | Type | Field |
|---:|---|---|
| 1 | u32 | number of logical iterations (maximum 100,000) |
| 2 | u32, repeated | tokens until the logical count is met |
| 3 | u32 | immediately after each token with bit 31 set, first iteration of that run |

A token with bit 31 clear stands for one iteration. Retail sign-extends bit
30 for that single value. A token with bit 31 set is a negative run length
(two's-complement); the following word is the run's first iteration. Retail's
writer uses runs for three or more values, but the reader accepts shorter
runs. The core keeps the decoded spans and checks the advertised logical
count without expanding a short wire run into a large allocation.

### Missing iterations in BeginDDD

`SmartArray<MissingIteration>::Serialize` (`0x4FA740`) reads the count.
Each `MissingIteration::Serialize` (`0x672750`) reads a u64 DAT file stamp,
a u32 iteration, an ID list to download and an ID list to purge. Each ID
list is a u32 count followed by that many u32 IDs (`0x672670`). The
QualifiedDataID type is inferred locally from the file stamp or the DAT
map. The wire contains only the IDs.

### Patch transfer: DataMessage and RequestData

The server sends one 0xF7E2 per offered record. The message is packed: the
compressed flag is a single byte and no field after it is padded.

| Opcode | Direction | Payload after the opcode | Retail routine (VA) |
|---|---|---|---|
| 0xF7E2 DataMessage | server to client | u64 DAT file stamp, u32 QualifiedDataID type, u32 data ID, u32 iteration, u8 compressed (0 or 1; any other value is an error), u32 pack version (3), u32 length (contents + 4), length - 4 content bytes | `DDD_DataMessage::Serialize` `0x4F8820`, pack `0x4F88C0` |
| 0xF7E3 RequestData | client to server | u32 QualifiedDataID type, u32 data ID | `DDD_RequestDataMessage::Serialize` `0x4F89F0` |

The pack's length counts its own four bytes (`Cache_Pack_t::SerializeOrWindow`
windows from the length word and zeroes it). Uncompressed contents are the
record exactly as a DAT stores it. Compressed contents are a u32 uncompressed
size and a zlib stream, the encoding of a DAT entry with its compressed flag.
The stamps are portal (high 1, low 0), cell (2, 1) and language (3, 1).

Retail (`CLCache::OnBeginDDD` `0x4FA660`, `RemovePendingDownload` `0x4FB290`) keeps a
pending-download map from each offered ID to its missing iteration. A record's
iteration is the one its DAT entry last changed in, not the offered iteration
that lists it: ACE sends a record several iterations list once, at its newest.
So native strikes a received record from every pending iteration of its DAT up
to the record's own iteration, and from none after it; an iteration whose list empties is
added to that DAT's iteration set (iterations apply per DAT and per whole
iteration, never per record), and once nothing is pending the client sends
EndDDD. Records saved before BeginDDD is processed still count. A DAT's
`0xFFFF0001` record is its serialized iteration set: a retail-era DAT holds
`(count, -count, 1)`, the iterations 1 to count. Retail has no timeout.

Native (#7539, ADR 0059) answers the interrogation with each DAT's installed
set (its `0xFFFF0001` record) joined with the iterations its per-server overlay
has applied, for portal, cell and language; a DAT without that record is left
out, and with no overlay open the list is empty as before. BeginDDD purges the
listed records and starts the pending downloads; each 0xF7E2 is stored in the
overlay (`AcCore/AcDatOverlay.h`), never in the player's DATs; EndDDD goes out
once nothing is pending, or after 120 seconds with no record so a stalled offer
cannot wedge the login. Native DAT reads lay the overlay over the installed
file. A server EndDDD ends the negotiation, and a DDD error during negotiation
fails the login. The high-resolution DAT is not reported (its stamp is not
established), so a server does not patch it.

During play, `CLCache::AsyncGetFromOtherSources` (`0x4F8C50`) copies the
qualified data ID unchanged into RequestData. The retail world callers pass
type 1 for `0xFFFF` landblocks, type 2 for `0xFFFE` landblock info, and type 3
for EnvCells (constructor calls at `0x52D0B6`, `0x52D11E`, and `0x52D18A`).
Native sends those same qualified IDs on the database queue for missing
records needed by movement or the dungeon map. The load waits for a matching
record or a 0xF7E4 error. A failed record is not requested again in that world
session, and a missing reply has no application-level timeout. ACE can send
the landblock info with the landblock. Both records use the ordinary 0xF7E2
store path, so the overlay can supply the info before or with the heights.
