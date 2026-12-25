# Allegiance and fellowship events

All fields are little-endian. Offsets are virtual addresses in the 2015
retail client. These types are inbound [GameEvents](physics-messages.md#0xf7b0-gameevent-envelope).
The payload starts at byte 16. The envelope object ID identifies the event's
recipient independently of any character ID in its payload. Strings use the
narrow [packed-text format](login-messages.md#packed-text), including padding.

| Type | Event | Payload, in order | Retail dispatch (VA) |
|---|---|---|---|
| 0x0020 | AllegianceUpdate | u32 update context, allegiance profile | `0x55C2A6` |
| 0x0003 | AllegianceUpdateAborted | u32 update context | `0x6A78B0` |
| 0x027A | AllegianceLoginNotification | u32 character ID, i32 login flag | `0x6A7880` |
| 0x027C | AllegianceInfoResponse | u32 queried character ID, allegiance profile | `0x6A83D0` |
| 0x02BE | FellowshipFullUpdate | fellowship profile | `0x6A7800` |
| 0x02BF | FellowshipDisband | empty | `0x6A6DE0` |
| 0x02C0 | FellowshipUpdateFellow | u32 character ID, fellow record, u32 update kind | `0x6A7660` |
| 0x00A3 | FellowshipQuit | u32 character ID | `0x6A6EA0` |
| 0x00A4 | FellowshipDismiss | u32 character ID | `0x6A6E10` |
| 0x01C9 | FellowshipFellowUpdateDone | u32 character ID in the retail layout, or empty as sent by ACE | `0x6A6E70` |
| 0x01CA | FellowshipFellowStatsDone | u32 character ID | `0x6A6E40` |

The `0x0020` case in `UIQueueManager::ProcessNetBlobData` (`0x55BCD0`)
passes the first u32 separately to `ClientAllegianceSystem` (`0x56AEC0`).
That handler assigns the profile and forwards the u32 to its update notice.
The allegiance UI's update listener (`0x492A60`) refreshes from the profile
without inspecting this word. The codec retains the context as sent.
The info response uses the same profile format and delivers it as query data.

## Allegiance profile

`AllegianceProfile::UnPack` (`0x5B7C80`) reads u32 total members and u32
total vassals, followed by the hierarchy (`0x5B8660`). These counts describe
the allegiance and are independent of the number of nodes in this message.
The hierarchy begins with a u16 node count and u16 format version. The
versioned fields below appear in table order before the node stream.
Retail writes version 11 and reads later version numbers using the same gates.

| Present in version | Fields | Layout |
|---|---|---|
| 1 through 5 | Obsolete spokesperson ID | u32 (retail skips it) |
| 6 and later | Officers | u32 header, then pairs of u32 officer ID and u32 officer level |
| 9 and later | Officer titles | u32 count, then that many packed strings |
| 2 and later | Broadcast state | i32 monarch time, u32 monarch count, i32 spokesperson time, u32 spokesperson count |
| 3 and later | Message of the day | packed text, packed setter name |
| 4 and later | Chat room | u32 ID |
| 7 and later | Bind position | u32 cell ID, f32 X/Y/Z, f32 quaternion W/X/Y/Z |
| 8 and later | Allegiance name | packed text, i32 last-set time |
| 10 and later | Locked flag | i32 |
| 11 and later | Approved vassal | u32 character ID |

The officer header uses the high byte for the bucket-size index and the low
24 bits for the entry count (`0x541380` to `0x5AFD40`). The title array
(`0x541380` to `0x5B8440`) uses the whole word for its count. The bind
position calls `Position::UnPack` (`0x5AA740`) and `Frame::UnPack`
(`0x535EE0`). The core retains the quaternion as sent and skips retail's
frame validation and derived rotation cache.

The root record starts at the end of the hierarchy header. Every later
record starts with a u32 parent ID. Each record then uses
`AllegianceData::UnPack` (`0x5B7940`):

| Field | Layout |
|---|---|
| Identity and XP state | u32 character ID, u32 cached XP, u32 tithed XP, u32 flags |
| Demographics and rank | u8 gender, u8 heritage, u16 rank |
| Level | u32 only when flags bit 0x08 is set |
| Leadership skills | u16 loyalty, u16 leadership |
| Online time and allegiance age | i32 online time and i32 age when flags bit 0x04 is set, otherwise one f64 legacy online time |
| Name | packed text |

Retail sets flag 0x10 locally when the level is absent and converts the
legacy time to an integer. The hierarchy also clears the root's pass-up-XP
flag. The core keeps the raw flags, the optional level and the time encoding
as received. It keeps nodes in wire order with their parent IDs, leaving
retail's hierarchy insertion, ordering and title lookup to consumers.

## Fellowship profile

`Fellowship::UnPack` (`0x5BA630`) reads:

| Field | Layout |
|---|---|
| Current roster | u32 table header followed by u32 character ID and one fellow record per entry |
| Fellowship name | packed text |
| Leader | u32 character ID |
| Settings | i32 share XP, i32 even XP split, i32 open, i32 locked |
| Departed members | u32 table header followed by pairs of u32 character ID and i32 value |

Both table headers store the entry count in the low 16 bits and the bucket
count in the high 16 bits (`0x56A830`, `0x56A410`). A zero bucket count
requires a zero entry count. The codec preserves wire order and table metadata
and leaves hash insertion policy to the consumer.

A fellow record (`Fellow::UnPack`, `0x5BAC10`) starts with nine u32 values:
cached XP, cached luminance, level, maximum health/stamina/mana, then current
health/stamina/mana. These are followed by i32 share-loot flags and the
packed character name. The 0x02C0 update kind is outside the record. Retail
dispatch updates the member record for every kind (`0x569E60`). The UI
uses 1 to refresh the roster, 2 to refresh stats, and 3 to refresh vitals
(`0x4908F0`). The bridge's calculated XP-share percentages and invite
state are separate from the wire roster.

A live ACE fellow update completion carried only the GameEvent envelope
(`0x01C9`). The retail dispatcher reads a u32 at the start of the body
without checking the length. The core accepts either an empty completion or
a full character ID and rejects a partial ID. Both completion events leave
the roster and the split flag alone.

### Even XP split

A full update assigns the server's split flag as sent (`0x56A160`).
Retail recalculates it locally (`0x5BA420`) after replacing an existing
member record or successfully adding a new member (`0x5BA870`,
`0x5BA5C0`). Every update kind takes this path, including a kind 3
vitals update with a new level and an update with an unchanged level.
Quit and dismiss recalculate after a successful removal (`0x56AC30`,
`0x56ACB0`, `0x5BA7C0`). An absent member's departure leaves the flag
alone. Disband and a departure naming the local character clear the
fellowship.

- With share XP disabled (zero), recalculation preserves the current flag.
- With share XP enabled, the flag is set if the roster is empty or its
  lowest level is at least 50.
- Otherwise, the highest level must be at most the leader's level plus
  five, and the leader's level must be at most the lowest level plus five.
  Both limits include equality. Members can span ten levels with the
  leader in the middle.
- Level comparisons and addition use unsigned 32-bit arithmetic. The
  leader lookup (`0x5BA2F0`) supplies the maximum u32 value if the leader's
  record is missing. A below-50 roster without its leader clears the flag
  until a later mutation recalculates it or a full update replaces it.

The shadow computes the flag over its projected roster. Retail also checks
departure times before admitting new members to a locked fellowship
(`0x5BA5C0`). The shadow still applies the server's member updates directly
and leaves this time-based admission policy to retail.

## Allegiance logins

Retail prints `<name> is logged in.` or `<name> has logged out.` (chat type 0) for AllegianceLoginNotification
(`0x492500`). The name comes from the local allegiance profile by character ID. An ID outside the profile prints nothing.

## Bounds and comparisons

Retail's outer dispatchers ignore some unpack failures. The profile can pass
the pre-header size into the hierarchy reader. The hierarchy accepts missing
versioned scalars in some cases, and the node and fellow readers reuse an
earlier length for the name. The core requires each complete field, including
packed-text padding, bounds counts by available bytes and resets the output
on a wrong type or truncated body. It ignores bytes after a complete body.
It reads older versions using their actual fields instead of applying the
retail profile's fixed modern minimum to all versions.

Compare allegiances using the recipient's node, root, parent links, counts,
and name. Compare fellowships by character ID, using the latest full
snapshot and the member and departure updates, including local split
recalculation. Display titles, roster ordering, computed XP-share
percentages and friendship are independent.
