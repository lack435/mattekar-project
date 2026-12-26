# Communication events

These layouts are little-endian. The addresses are virtual addresses in the
2015 retail client. `UIQueueManager::HandleOrderingForBlob` (VA `0x55DEE0`)
passes the inner type and body of a [GameEvent](physics-messages.md#0xf7b0-gameevent-envelope)
to `ProcessNetBlobData` (`0x55BCD0`). It also passes unwrapped messages to
the same dispatcher. The core accepts both forms and keeps the object ID and
sequence when an envelope is present. The envelope's object ID and a
speaker or target ID in the body are independent fields.

## Packed text

All strings use the legacy narrow [packed-text format](login-messages.md#packed-text).
A u16 byte count of 0xFFFF is followed by a u32 count. Then come the counted
bytes and padding through the next four-byte boundary. A zero count is valid
and still takes padding. The reader discards one counted terminal NUL and
preserves other bytes, including embedded NULs and bytes above 0x7F. It
requires the padding bytes and accepts any values in them. Retail's
`AC1Legacy::PStringBase<char>::UnPack` (`0x4FD460`) advances over the padding
without checking the length.

The retail writer (`0x4FD290`) uses the short count through 0xFFFE, omits its
in-memory terminal NUL and writes zero padding (`0x4FD1B0`). The core's
encoders take the already encoded narrow bytes without a terminator and
write the same layout. They do not perform a Unicode conversion or apply
chat command length limits.

## Inbound

The payload column begins immediately after the u32 message or inner event
type. The order shown is the wire order. Each `CM_Communication` dispatch
routine begins at the listed address.

| Type | Name | Payload | Retail dispatch (VA) |
|---|---|---|---|
| 0x02BB | HearSpeech | packed text, packed speaker name, u32 speaker ID, u32 chat type | `0x6A5D10` |
| 0x02BC | HearRangedSpeech | packed text, packed speaker name, u32 speaker ID, f32 range, u32 chat type | `0x6A5B10` |
| 0x02BD | HearDirectSpeech | packed text, packed speaker name, u32 speaker ID, u32 target ID, u32 chat type, u32 secret flags | `0x6A5920` |
| 0x0147 | ChannelBroadcast | u32 channel ID, packed speaker name, packed text | `0x6A5830` |
| 0x0148 | ChannelList | packed string list | `0x6A6390` |
| 0x0149 | ChannelIndex | packed string list | `0x6A6300` |
| 0x01E0 | HearEmote | u32 speaker ID, packed speaker name, packed text | `0x6A5A20` |
| 0x01E2 | HearSoulEmote | u32 speaker ID, packed speaker name, packed text | `0x6A5C20` |
| 0x01F4 | SetSquelchDB | squelch database | `0x6A4840` |
| 0x0295 | Recv_ChatRoomTracker | ten u32 room IDs | `0x6A4DD0` |
| 0xF7E0 | TextboxString | packed text, u32 chat type | `0x6A5E90` |
| 0x02EB | TransientString | packed text | `0x6A5F30` |
| 0x0004 | PopUpString | packed text | `0x6A5E00` |
| 0x0317 | TransientString alias | packed text | `0x6A56F0` |
| 0x0318 | PopUpString alias | packed text | `0x6A5790` |
| 0x01C3 | QueryAgeResponse | packed subject name, packed duration text | `0x6A3C60` |
| 0x02C9 | PortalStormBrewing | f32 storm level | `0x6B03E0` |
| 0x02CA | PortalStormImminent | f32 storm level | `0x6B0410` |
| 0x02CB | PortalStorm | none | `0x6B03B0` |
| 0x02CC | PortalStormSubsided | none | `0x6B0440` |
| 0x028A | WeenieError | u32 error code | `0x6A48C0` |
| 0x028B | WeenieErrorWithString | u32 error code, packed text | `0x6A5FD0` |

TextboxString is also the [login MOTD](login-messages.md#world-info-motd-and-friendsupdate).
TransientString's display type (0x1A) comes from the leaf at `0x57E170`. No
chat type is sent. The codec keeps the wire fields.

### Player killer deaths

The TextboxString handler (`0x581570`) looks for `[PKDe]` in the text: the server's tag for one player killing
another, sent to everyone. With player option 52 ("Listen to PK death messages") off, the line
is dropped. With it on, every tag is removed and the line prints in the message's chat type.

### WeenieError text

Neither error event carries its sentence. The client's failure handler
(`0x572760`) switches on the code and composes its English literals
from the executable; the DAT string tables do not hold these sentences. Most cases
add the literal to chat with a fixed chat type, usually `0x1A`, which is also
shown centre-screen. A WeenieErrorWithString case formats the literal
with the string as its `%s`, for example `0x051B` "You have entered the %s
channel.\n" and `0x051C` "You have left the %s channel.\n" (chat type 0).
Stock `/off help` and `/on help` print exactly these, in chat type 0.

Native keeps the code -> (chat type, sentence) mapping in
`AcNativeWeenieErrorText.cpp`. The remaining compound cases in the 2015
switch use the supplied wide string, not a fresh object-name or player-state
lookup. The same argument can occur more than once. Native substitutes every
`%s` in the sentence without interpreting any formatting tokens in the argument.
Unknown codes produce no chat line, even when the server supplied a string.
Native logs their code and argument for diagnostics. This mapping does not
depend on a server implementation's code list.

The compound and shared-body cases below cover 70 distinct values:
`0x046A` and `0x0528` each have two error-enum names. Both event forms enter the same
switch. The argument is empty for WeenieError; WeenieErrorWithString converts
its narrow text to wide text before entering the switch (`0x57D960`).

| Codes | Chat type | Stock text construction |
|---|---|---|
| `0x0023`, `0x0037`-`0x0039` | `0x1A` | Fixed "Unable to move to object!" after cancelling the target mode; the text needs no object lookup. |
| `0x0024` | `0x1A` | Global string "You can't jump while in the air", initialized at `0x70A4F0`. |
| `0x0048` | `0x1A` | Global string "You can't jump from this position", initialized at `0x70A4B0`. |
| `0x0049` | `0x1A` | Global string "You're too loaded down to jump", initialized at `0x70A530`. |
| `0x001E`, `0x04CE` | 0 | Argument + " is too busy to accept gifts right now.\n". |
| `0x002B` | 0 | Argument + " cannot carry anymore.\n". |
| `0x03EF` | 0 | Argument + " is not accepting gifts right now.\n". |
| `0x046A` | 0 | Argument + " doesn't know what to do with that.\n". |
| `0x04CF` | 0 | Argument + " cannot accept stacked objects. Try giving one at a time.\n". |
| `0x004E`, `0x004F`, `0x04F4`, `0x04F5`, `0x04FB`, `0x050A` | 7 | One argument in the corresponding spell-failure sentence. The literal `$s` in `0x004F` and `0x04F4` stays literal, matching stock's spelling. |
| `0x0050`, `0x0052`, `0x0053`, `0x04F6`, `0x04F8` | 7 | Repeat the same argument twice in the spell-failure sentence. `0x04F8` builds the equivalent line by concatenating argument, middle phrase, argument and "!\n". |
| `0x04F7`, `0x04F9`, `0x04FA`, `0x0509` | 7 | Argument followed by the corresponding spell-failure suffix and newline. |
| `0x04BF`, `0x04C0` | `0x1A` | "The %s was not suitable for salvaging." / "The %s contains the wrong material."; use "item" when the argument is empty. |
| `0x04CA` | `0x1A` | "Only %s may use that item's magic.". |
| `0x04D5` | 0 | The equipped-item skill refusal repeats the same skill argument twice; keep stock's double spaces and final newline. |
| `0x04DE`, `0x04DF` | 0 | Copy the complete argument and append one newline, including when it already ends in a newline. |
| `0x04FF` | `0x1A` | Argument + " is already at full health!". |
| `0x050B`-`0x050D` | 0 | Argument + the open-fellowship, closed-fellowship or new-leader suffix, respectively, with final newline. |
| `0x0510`, `0x0514`, `0x0515` | 0 | Each housing-hook limit sentence repeats the same hook-group argument twice. |
| `0x0517` | 0 | Argument + " is not close enough to your level.\n". |
| `0x0518` | 0 | "This fellowship is locked; " + argument + " cannot be recruited into the fellowship.\n". |
| `0x051E` | 0 | Argument + " will not receive your message, please use urgent assistance to speak with an in-game representative\n". |
| `0x051F` | `0x1A` | "Message Blocked: " + argument; no added newline. |
| `0x0521`, `0x0522` | 0 | Argument + the added-to / removed-from hear-list suffix, with final newline. |
| `0x0528` | 0 | Fixed "The fellowship is locked; you cannot open locked fellowships.\n"; ignore the argument. |
| `0x052C`, `0x052E` | 0 | One argument in the snooping success / failure sentence, with final newline. |
| `0x054D` | `0x1A` | "The %s is currently in use.\n". |
| `0x055E` | 0 | Copy the argument verbatim, without adding a newline. |
| `0x0565`-`0x0569`, `0x056B`, `0x056C`, `0x0571`-`0x0573` | 0 | Fixed allegiance-name/title result sentences; their formatting calls have no argument slots. `0x0571` shares the too-long-name sentence with `0x0566`. |
| `0x0580` | 0 | Repeat the argument twice in the temporary allegiance-chat gag sentence; no added newline. |
| `0x0583` | 0 | "You have restored allegiance chat privileges to %s."; no added newline. |
| `0x058A` | 0 | Argument + " cowers from you!\n". |
| `0x003B`, `0x003C` | none | No chat text: both index the switch's default (`0x57621A`), which only releases the argument. They are MoveTo cancel reasons; a teleport cancels a walk with `0x3C` (#6038, [object-update](object-update.md)). |
| `0x04B8`-`0x04BA` | none | No chat text. The switch calls the abuse-report response notice at `0x6A32D0`; the abuse panel changes its page-three text (`0x4BCE40`). This formatter suppresses a generic chat fallback and does not implement that separate panel. |

The compound cases use wide-string copying (`0x402070`), append/concatenation
(`0x408800` / `0x4086C0`) or formatting (`0x4027B0`, also `0x480980` for
`0x051F`). The supplied argument already carries the object, character, skill,
fellowship or hook-group name. No extra world-state access is required to compose
these lines. Destinations remain fixed by the case: only type `0x1A` also requests
centre-screen text. Empty known output produces no chat line.

#### Complete failure-switch enumeration

The installed client's failure handler at `0x572760` was checked from its
instructions, independently of a server's code list. Starting at the dispatch
tree at `0x5727D3`, evaluating its unsigned comparisons and table lookups for
every code `0x0000`-`0xFFFF` finds 344 non-default cases, ending at `0x0593`.
The remaining high unsigned boundaries (`0x10000`, `0x7FFFFFFF`,
`0x80000000`, `0xFFFFFFFE`, `0xFFFFFFFF`) also select the default. The last
table is bounded through `0x0593`; no higher case is reachable.

The walk follows each comparison and direct branch, evaluates `lea` and
`movzx`, and reads the byte-index and target-address tables from the installed
PE image. Every conditional branch in the dispatch uses the preceding
comparison's flags. In particular, `0x0017`-`0x004E` uses the byte table at
`0x57629C` and the target table at `0x576248`.

All 344 cases have a row in `AcNativeWeenieErrorText.cpp`. The earlier table's
only extra rows were the deliberately empty `0x003B` and `0x003C` entries;
they also take the stock default. The complete cased set, with inclusive
ranges, is:

```text
0017 001D-001E 0020 0023-0024 0026 0028-002B 0036-003A
003D-003E 0048-004A 004D-0054 03EE-03EF 03F1 03F7-03FA
03FE-0404 0407-0408 040A-040C 0413-0414 0416 041D-041F
0422-0425 0427-0429 0432-0435 0437-043F 0445 045C-045F
0466 0469-046A 0474 047F-0482 0488-048C 048E-04A8
04AA-04BA 04BD-04CC 04CE-04DA 04DD-0510 0512-051C
051E-053B 053E-0593
```

The default at `0x57621A` only releases the retained wide string and returns;
it makes no chat call. Both error event forms enter the same switch, so an
uncased code is silent even when the server supplied text. This includes
`0x0451` and `0x0455`, as well as values above the last case.

### Informational notices and character time

The instructions at `0x6A56F0` and `0x6A5790` unpack narrow text using
`0x4FD460`, then call the same leaves as the older transient and popup
events: `0x57E170` and `0x580B90`, respectively. The aliases retain their
wire types; native delivery uses the existing centre-screen text and server
notice dialog paths. An unwrapped popup has no recipient ID. An enveloped
popup for another object is not presented to the local player.

QueryAgeResponse supplies already formatted duration text, not seconds.
The display leaf at `0x571FA0` tests the subject string's in-memory length,
including its terminal NUL: one means self and prints
`You have played for <duration>.\n`; otherwise it prints
`<subject> has played for <duration>.\n`. The core strips a counted
terminal NUL, so a self response has an empty decoded subject. A one-letter
subject remains a named subject. The unpacker at `0x4FD460` normalizes both
zero-count and one-NUL strings to the same empty value.

`/age` and `/birth` (also `@`, case-insensitive) send GameActions `0x01C2`
and `0x01C4`, each followed by u32 zero for the local player. Their writers
are `0x6A2440` and `0x6A2510`. Retail's ordinary command handlers ignore
arguments. Its privileged `/age` selected-player override is outside the
native ordinary-player command route. Birth's server answer uses ordinary
server text; there is no separate native date calculation.

The storm display leaves `0x565D70`, `0x565E40`, `0x565F10` and `0x565CD0`
select these lines, in event order:

- Brewing: `This area is getting too crowded - a Portal Storm is brewing.`
- Imminent: `A Portal Storm is imminent - leave this crowded area!`
- Storm: `The Portal Storm has teleported you away from the crowded area!\n`
- Subsided: `The Portal Storm has subsided`

Brewing, imminent and subsided use display type `0x1A`; storm uses scroll
type zero. The first two retain the transmitted level; storm and subsided
announce level zero. Native routes the warnings through its existing system
text surface. The notices do not perform movement: server teleport messages
remain authoritative. The brewing and imminent leaves call
`CPhysicsObj::play_script` (`0x513D60`) for the loaded local player's
physics object with script type 0x73. They pass intensities 0.0 and 1.0
respectively, independent of the notice's level. The other two leaves do
not play this cue. Native resolves the type through the player's script table
and publishes the resulting script on the normal
[rendering ring](physics-messages.md#0xf755-playscripttype). A live stock
brewing/imminent pair entered that ring only. The separate ring for incoming
server PlayScriptType messages remained unchanged.

ChannelBroadcast has no speaker ID or chat type in its body. The display
handler (`0x571960`) uses an empty speaker name for its own broadcast and
supplies the chat type based on the channel and speaker. It creates any
`<Tell:...>` link itself. The separate Turbine Chat room transport supplies
room sender metadata to its own callback (see [the chat
notes](../offsets/chat.md#room-sender-id-2261-v120-live-verified-2026-10-02-on-rethree)).

The packed string list (`0x6A6200`) is a u32 count followed by that many
packed strings. The packet contains no channel ID in either response.
The ChannelIndex (`0x57DE90`) and ChannelList (`0x57E000`) consumers
write a heading to ordinary system chat, even with no entries. Then they
write each entry in wire order, prefixed by three spaces and followed by a
newline. Native groups the heading and rows in one chat event so the bounded
queue keeps the reply together.
Retail uses a signed loop bound and reuses the initial size limit for each
string. The core rejects counts with bit 31 set and bounds each string by
the actual remaining bytes. The retail dispatchers ignore some unpack
failures and read some fixed fields without bounds checks. The core requires
every field and clears the result on wrong type or truncation. Extra bytes
after the specified layout are ignored.

### Speaker markers and Olthoi text

The wire sender name is kept verbatim, including its speaker markers. The
display leaves for speech (`0x572070`), direct speech (`0x572370`) and
emote (`0x57D9B0`) check for `^` anywhere in the name first. When present,
they trim trailing `^` and never garble. Otherwise any `&` marks an Olthoi
speaker and the leaves trim trailing `&`. The leaves substitute locally
chosen words when speaker and listener disagree on being Olthoi, unless
PlayerDescription bool 0x81 is set. A garbled tell can print regardless of
target. The original words are on the wire. Soul emote's leaf (`0x57DDF0`)
ignores the player's own event and adds the `^` marker to the name before
calling the emote leaf, so that added marker is local. See [speaker markers
and the Olthoi garble](../offsets/chat.md#speaker-markers-and-the-olthoi-garble-4694-static-live-symptom-2026-11-23).
Ranged speech goes through a separate range test (`0x58AD90`) using the
wire float. The codec performs no display formatting, marker stripping,
garbling, distance checks or squelch processing.

### Squelch database

`SquelchDB::UnPack` (`0x6B27D0`) reads these three records in order.

| Record | Wire layout | Retail reader (VA) |
|---|---|---|
| Accounts | hash header, then packed name and u32 value per entry | `0x6B23C0` |
| Characters | hash header, then u32 character ID and SquelchInfo per entry | `0x6B28F0` |
| Global | SquelchInfo | `0x6B2090` |

Each hash header is a u16 entry count followed by a u16 bucket count. A
nonempty table requires a nonzero bucket count. Retail keeps the first
account value for duplicate keys and normally refuses duplicate character
IDs. Account values are carried on the wire even though the squelch check
uses only membership (`0x6B2360`). The codec preserves the account entries
in wire order, including duplicates, and refuses duplicate character IDs.

SquelchInfo is a u32 mask word count, that many u32 mask words (low word
first), packed name, and a u32 zone flag. The vlong reader (`0x5B1F70`)
sets no upper limit on the mask word count. The codec bounds it by the
actual remaining bytes, retains every word, and preserves the zone flag
as a raw word. These records have no optional fields.

Retail's dispatcher ignores the database unpack result, and nested readers
can receive the original length instead of the remaining length. The core
requires complete records and ignores trailing bytes.

The stock Social list projects nonempty character records. Their zone flag
marks the row as account-wide (`GatherSquelch` from the bridge). Account
hash keys participate in receive filtering and are not extra panel rows.
For a speech category, the global mask bit wins, then the account-name
entry and character-ID mask bit are checked. Spellcasting (17) skips the
individual rows. `All` (1) as a mask query checks the first 128 bits, not
bit 1 alone (`0x6B1B20`, `0x6B2360`).

The stock `/squelch` and `/unsquelch` writers (`0x57CD20`, `0x57CE40`)
use a named target and zero IID for character edits, defaulting to type 1.
`-account` selects the account writer and `-reply` takes the last teller's
name. The Social panel's character removal uses the stored IID instead.
`/filter -Tell` and `/unfilter -Tell` use the global writer with type 3.
The commands without arguments read the current database locally. ACE
omits the initial event when there are no saved entries or global filters.
It sends a saved nonempty list at login and a fresh database after the
stock edits, including the global Tell filter. A generated peer's tell was
hidden under each of those three scopes and returned after removal.

### Global filter

`IsSquelched` (`0x58A000`) answers for a type only when `IsLegalChannel`
(`0x6B0E10`) allows it: 2, 3, 6, 7, 12, 16 to 19 and 21 to 25, or the query
type 1 (All). Text of any other type always shows, under global All too.
Besides speech and channels, retail asks with no speaker (IID 0, an empty
name), so only the global filter can hide these lines:

| Line | Type asked | Retail (VA) |
|---|---|---|
| TextboxString (`0xF7E0`) | its own | `0x581570` |
| A hit, given or taken | 6 | `0x56C160`, `0x56E166` |
| An evasion, of or by the player | 6 | `0x56D370`, `0x56D4F0` |
| A spell's expiry | 7 | `0x569460` |
| A salvage result | 25 | `0x5663C0` |

Hits print in types 21 and 22 and a salvage result in 0; those types do not
filter them. Killer, victim and nearby death lines are not asked about, nor is
any other line the client writes itself. In the native client a filtered hit
keeps its floating combat text.

### Room tracker

The [ChatRoomTracker event](first-light-messages.md#chatroomtracker-0x0295)
supplies the room IDs used by the separate
[Turbine Chat transport](turbine-chat.md).

## Outbound

All rows are [GameActions](physics-messages.md#0xf7b1-gameaction-envelope).
The caller supplies the u32 sequence. The following fields begin at byte 12.
The action builder has no transport or sequence-counter side effects.

| Action | Name | Payload | Retail writer (VA) |
|---|---|---|---|
| 0x000F | SetAFKMode | u32 mode | `0x6A4D00` |
| 0x0010 | SetAFKMessage | packed text | `0x6A5260` |
| 0x0015 | Talk | packed text | `0x6A53E0` |
| 0x0032 | TalkDirect | packed text, u32 target ID | `0x6A54A0` |
| 0x0058 | ModifyCharacterSquelch | u32 add/remove, u32 target ID, packed target name, u32 chat type | `0x6A50F0` |
| 0x0059 | ModifyAccountSquelch | u32 add/remove, packed target name | `0x6A5000` |
| 0x005B | ModifyGlobalSquelch | u32 add/remove, u32 chat type | `0x6A4B20` |
| 0x005D | TalkDirectByName | packed text, packed target name | `0x6A55A0` |
| 0x0145 | AddToChannel | u32 channel ID | `0x6A48F0` |
| 0x0146 | RemoveFromChannel | u32 channel ID | `0x6A4C30` |
| 0x0147 | ChannelBroadcast | u32 channel ID, packed text | `0x6A4E50` |
| 0x0148 | ChannelList | u32 channel ID | `0x6A4A50` |
| 0x0149 | ChannelIndex | none | `0x6A49C0` |
| 0x01DF | Emote | packed text | `0x6A4F40` |
| 0x01E1 | SoulEmote | packed text | `0x6A5320` |
| 0x0216 | ClearPlayerConsentList | none | `0x6A1FA0` |
| 0x0217 | DisplayPlayerConsentList | none | `0x6A2180` |
| 0x0218 | RemoveFromPlayerConsentList | packed player name | `0x6A3A60` |
| 0x0219 | AddPlayerPermission | packed player name | `0x6A39A0` |
| 0x021A | RemovePlayerPermission | packed player name | `0x6A3B20` |

ChannelBroadcast uses the same inner type in both directions. The outbound
form has no sender string and the server's broadcast has one. Outbound channel
controls and the target ID in TalkDirect are already four-byte aligned. Retail's
explicit cursor rounding at those positions therefore adds zero bytes.

### Legacy channel directory commands

The stock `/index` handler (`0x56F3F0`) calls ChannelIndex unconditionally.
Extra arguments have no effect. The `/clist` handler (`0x57B780`) requires one
argument and resolves it case-insensitively with the legacy lookup at
`0x5D0190`. Slash and at-sign prefixes both dispatch the commands. Spaces
separate arguments. Quotes and commas within an argument are literal.

| Channel ID | Accepted names |
|---|---|
| `0x00000001` | `abuse` |
| `0x00000002` | `ad`, `admin` |
| `0x00000004` | `au`, `audit` |
| `0x00000008` | `av`, `av1`, `advocate`, `advocate1` |
| `0x00000010` | `av2`, `advocate2` |
| `0x00000020` | `av3`, `advocate3` |
| `0x00000200` | `sent`, `sentinel` |
| `0x00000400` | `help` |
| `0x00000800` | `fellowship`, `fellows`, `fellow`, `f`, `group`, `g`, `party` |
| `0x00001000` | `vassals`, `vassal`, `v` |
| `0x00002000` | `patron`, `p` |
| `0x00004000` | `monarch`, `m` |
| `0x01000000` | `co-vassals`, `covassals`, `covassal`, `c` |
| `0x02000000` | `allegiance`, `a`, `ab` |
| `0x08000000` | `celestialhand`, `celhan` |
| `0x10000000` | `eldrytchweb`, `eldweb` |
| `0x20000000` | `radiantblood`, `radblo` |
| `0x40000000` | `olthoi`, `ol` |

Wrong arity displays "Please specify the channel name." An unresolved name
raises local WeenieError `0x422` ("That channel doesn't exist."). Both use text
type `0x1A` with the screen flag and neither sends a GameAction. A recognized
name sends a request even without membership. The server controls the reply.

`/on` (`0x57B850`) and `/off` (`0x57B920`) change legacy channel membership.
They take the same one argument, through the same lookup and refusals as
`/clist`. A recognized name sends AddToChannel (`0x0145`) or RemoveFromChannel
(`0x0146`) with its u32 channel ID: 16 bytes on queue 3, as measured from stock
on ACE. These are the legacy server membership list that `/clist` reports, not
the Turbine room preferences `/join` and `/leave` edit. ACE answers `/off help`
with its left-channel text, and `/clist help` then omits the character. `/on help`
answers with the entered-channel text and restores the entry. The native session
sends both through the same path as `/clist` (#5899).

### Fellowship and directed allegiance chat

Retail's registered group commands (`0x57BF00`, delegating to `0x578270`)
send ChannelBroadcast (`0x0147`) with the following verified channel IDs.

| Aliases | Outbound channel |
|---|---|
| `fellowship`, `fellows`, `fellow`, `f`, `group`, `g`, `party` | `0x00000800` |
| `patron`, `p` | `0x00002000` |
| `monarch`, `m` | `0x00004000` |
| `co-vassals`, `covassals`, `covassal`, `c` | `0x01000000` |
| `vassals`, `vassal`, `v` | `0x00001000` |

An empty message produces the local transient broadcast-text prompt. With
text, retail sends the request even while solo. ACE decides which members
receive it. Stock observed WeenieError for missing fellowship (`0x50F`),
missing allegiance (`0x414`), and a member with no vassals sending to the
vassal channel (`0x423`). These channel IDs are distinct from the room IDs
used by Turbine Chat.

On receive (`0x571960`), an empty speaker name identifies the server's
echo, and a non-empty one identifies an incoming line. A `0x1000` message
is directed to vassals and arrives as a message from their patron. A
`0x2000` message is directed to the patron and arrives from a vassal.
A `0x4000` message is directed to the monarch and arrives from a follower.
Fellowship is text type `0x13`. The three directed channels use `0x0B` for
the echo and `0x0A` for the recipient, and co-vassals uses `0x0A` for both.
This payload contains a speaker name without an object ID. Retail calls the
squelch check (`0x58A000`) with IID zero, an empty name, and the selected text
type. Fellowship therefore honors the global filter while personal entries
for the displayed sender leave the broadcast visible. Native uses the same
inputs for legacy broadcasts.

For a vassal sending to co-vassals, the tested ACE server sent the sibling a
`0x01000000` event and the patron a `0x2000` event. The native receiver uses
the returned channel on each event to select the display form.

### Legacy allegiance broadcast

The `0x0147` receive handler (`0x571960`) gives channel `0x02000000` a
separate presentation. The empty-name echo reads `[Allegiance Broadcast] You
say, "text"`. With a sender name it reads `[Allegiance Broadcast] Name says,
"text"` and only the name is a tell link, with IID zero. Both forms use text
type `0x0A` (Social) and end with a newline in the retail log. The native UI
receives a single log entry with the same category and speaker span.

The receive handler passes IID zero, an empty name, and type `0x0A` to the
squelch check (`0x58A000`). Its legal-channel table (`0x6B0E10`) excludes
`0x0A`, so a delivered legacy line still appears under the global Allegiance
filter (type `0x12`) or global All. Fellowship's type `0x13` passes the
legal-channel check and can be filtered. `/allegiance` continues to use Turbine Chat
(`0xF7DE`), with its own Allegiance filter category.

Stock `/ab` has its own handler, `DoAllegianceBroadcast` (`0x576FC0`). It joins
the arguments as `JoinArgs` does and, when there is text, sends
ChannelBroadcast (`0x0147`) on `0x02000000`. Bare `/ab` sends nothing. The
native client sends the same request for `/ab` with text (#5990); `/a` stays
the Turbine Chat allegiance room. ACE authorizes it for an allegiance
Speaker or higher and applies its Allegiance squelch before sending. Its
current handler supplies the sender name to each eligible online member,
including the original speaker when eligible, so that copy uses the named
presentation too. The empty-name form remains valid for servers that send it.

The remaining names registered by `ChannelSystem::GetChannelName` (`0x5D0D20`)
fall into these groups. The lookup controls the name displayed for an event.
Channel access and delivery are server decisions.

| Legacy IDs | Stock display |
|---|---|
| `0x1`, `0x400` | Abuse and Help support traffic. Both echo and receipt use the dedicated types `0x0E` and `0x0F` respectively. ACE restricts Abuse sending to Advocate or higher and accepts Help from a player. |
| `0x2`, `0x4`, `0x8`, `0x10`, `0x20`, `0x200` | Admin, Audit, Advocate 1/2/3, and Sentinel are staff or volunteer channels that use the generic channel presentation. |
| `0x04000000` | FellowBroadcast is player-facing fellowship traffic. An empty name displays the message body alone as Fellowship (`0x13`), and a named sender uses the generic receive presentation. |
| `0x08000000`, `0x10000000`, `0x20000000`, `0x40000000` | Celestial Hand, Eldrytch Web, Radiant Blood, and Olthoi have named player-facing displays through the generic legacy handler. |

The generic branches display echo type `0x09` and incoming type `0x08`.
They substitute `<unknown>` when the stock name lookup fails.

| ID | Name from `0x5D0D20` |
|---|---|
| `0x1`, `0x2`, `0x4` | `Abuse`, `Admin`, `Audit` |
| `0x8`, `0x10`, `0x20` | `Advocate 1`, `Advocate 2`, `Advocate 3` |
| `0x200`, `0x400` | `Sentinel`, `Help` |
| `0x800`, `0x1000`, `0x2000`, `0x4000` | `Fellowship`, `Vassals`, `Patron`, `Monarch` |
| `0x01000000`, `0x02000000`, `0x04000000` | `Co-vassals`, `Allegiance`, `FellowBroadcast` |
| `0x08000000`, `0x10000000` | `Celestial Hand`, `Eldrytch Web` |
| `0x20000000`, `0x40000000` | `Radiant Blood`, `Olthoi` |

The generic echo reads `You say on the <name> channel, "text"`. A named
sender reads `<name of sender> says on the <name> channel, "text"`, with the
sender a tell link. Retail appends that link's opening tag without formatting
it, so its target is the literal `%s`. Native links the name with IID zero, as
for the other legacy lines. The FellowBroadcast echo is the body alone, without
quotes. Native displays every channel this way (#5915).

### Legacy channel speech

`DoCommand` (`0x57EFF0`) tries the registered handler first. Only then does it
call the legacy channel route (`0x578270`), and only when the line has at least
one argument. That route resolves the command word through `0x5D0190`. Any ID
other than zero and Help (`0x400`) sends ChannelBroadcast (`0x0147`) with
`JoinArgs` of the arguments: the words rejoined with single spaces, with quotes
and commas literal. A name that resolves to nothing, or a channel name with no
text, falls through to Talk as an `@` command. The registered group commands
reach the same route through `0x57BF00`, which first prompts for empty text.

So `/celhan`, `/eldweb`, `/radblo` and `/ol` with text speak on the society
channels, as do the staff names (`/admin`, `/av1`, `/sent`, `/abuse`, ...).
`/allegiance`, `/ab` and `/help` have registered handlers. `/a` and `/olthoi`
are Turbine Chat rooms (`StartupTurbineChatSystem`), so neither reaches this
route. The client checks nothing about membership. ACE's `0x0147` handler
authorizes the staff channels by access level, answering WeenieError `0x423`
("You can't use that channel.") when refused. An authorized sender who is on the channel's
`/on` list reaches every online member through `BroadcastToChannel`, the
sender included, and the sender's copy has an empty name. A sender off the
list gets nothing back. It has no case for the four society IDs or
FellowBroadcast and drops them without a reply. The native session sends the
same requests (#5915). Live, on ACE, with an admin character in Arwic, stock and
native behaved the same. `/celhan` with text drew no reply. `/celhan` alone drew
ACE's `Unknown command: celhan`. After `/on admin`, `/admin a  b   c` echoed
`You say on the Admin channel, "a b c"` (type `0x09`).

### Tell history

`DoReply` (`0x5786E0`) accepts `reply`, `r`, and `rp`. It uses the last teller's
object ID in TalkDirect. The normal HearDirectSpeech display path (`0x572370`)
records a player sender (IID `0x50000001` through `0x6FFFFFFF`) when the local
player is the target. Self-tells and the Olthoi garble path leave that history
alone. Public and channel speech use other receive handlers.

`DoTell` (`0x578C10`) remembers the explicit recipient name before sending the
name-based action. `DoReTell` (`0x5789A0`) accepts `retell` and `rt`, and sends
that name through TalkDirectByName. Reply uses the received identity, and the
named recipient stays available to Retell even if the server refused the tell.

The handlers trim the message. Reply without text displays
`You must specify the text you wish to say!`. Reply without a teller displays
`Someone must @tell you first!`. Retell without text is consumed silently.
Retell with text but without a name displays `You must first provide a name
using @tell`. The messages are local chat notices (type `0x1A`). Once the
recipient is resolved, delivery and failure feedback come from the usual
private-tell actions.

Native Reply sends the teller's name through TalkDirectByName instead
(#8222). ACE resolves a TalkDirect target only in the sender's own and adjacent
landblocks and answers anyone further away with `0x052B`
(`That person is not available now.`), so retail's IID reply cannot reach a
teller in another town there. The recorded name drops the Olthoi `^`/`&`
suffix; a teller with no name falls back to the IID.

Native history belongs to the active character session. The shared chat entry
offers the command to Decal before resolving either alias, and closing the
session clears both recipients.

### Text and soul emotes

`DoEmote` (`0x5798A0`) routes `emote`, `em`, `e`, and `me` through Emote
(`0x01DF`). The `:` and `;` prefixes enter the same handler. It joins
arguments with single spaces and consumes an empty message silently.
HearEmote (`0x01E0`) supplies the sender and the text to both participants.
The chat line uses type `0x0C` and joins the name and text with a space
unless the text begins with an apostrophe.

The marked pose path (`0x581190`) resolves a known pose in the installed
ChatPoseTable. `*wave*` or `<wave>` in local speech, including `/say *wave*`, requests
the Wave motion and sends SoulEmote (`0x01E1`). The sender sees the pose's
first-person string locally and ignores its own HearSoulEmote (`0x01E2`).
Other players see the third-person string with the sender's name and ID.
The speech path (`0x581F70`) looks for one `*...*` pair and one `<...>` pair,
case-insensitively, then again from after that `<...>` pair until no `<` is
left. It removes a recognized pose and sends any remaining speech with the
normal Talk action, keeping the spacing around the pose. An unrecognized pair
stays in the text. `/say` first rejoins its words with single spaces.
Asterisks in a custom text emote are literal.

The portal DAT record `0x0E000007` starts with the file ID and two hash
tables. Each header holds a u16 entry count and a u16 bucket count. The
first table maps a packed narrow pose alias to a packed motion name. The
second maps each packed motion name to two packed strings, local text
and broadcast text. `ChatPoseTable::UnPack` is at `0x4FD950` and lookup
at `0x5718A0`. The local phrase is joined with `You`. The broadcast phrase
substitutes `%p` using the player's gender quality `0x71`.

At `0x581266`, the pose path passes the resolved motion name to the retail
resolver at `0x6B5B60`. That resolver compares the name case-insensitively
and uses the corresponding full MotionCommand value. The 74 distinct motion
names in the installed alias table are all animation emotes. The command goes
to `CommandInterpreter::HandleKeyboardCommand` (`0x6B45D0`), which has no list
of allowed emotes, so a server's own pose table may name any other emote.
Native resolves the resolver's 89 animation emotes into the
shared player motion route and takes the local and broadcast text from
the installed DAT.

The action bit `0x10000000` identifies one-shots, including WaveHigh
(`0x1300008E`) and YMCA (`0x1200009B`). The cycle bit `0x40000000`
identifies held poses, including BowDeepState (`0x430000EC`) and ATOYOT
(`0x420000F9`). See [animated emotes](native-gameplay-input.md#animated-emotes)
for movement publication and cancellation. An unrecognized motion name
leaves any installed pose text available to the chat route.

### AFK and squelch

The AFK command passes 1 for on and 0 for off, and checks the current AFK
quality first (`0x57C1C0`). That is boolean 110, which the server sets through
PrivateUpdateBool (`0x02D1`, [shadow state](shadow-state.md#private-quality-updates)).
`@afk` and `@afk on` send 1 only when it is clear, and `@afk off` sends 0 only
when it is set. `@afk msg` joins the remaining words, trims them, keeps at most
192 characters and adds a linefeed. It then echoes "New AFK message set:" with
the text, or with the default line when there is none. Any other argument shows
the help. The AFK message uses the same narrow text field as other
GameActions. The codecs preserve the supplied mode word and text. The native
chat entry runs the same command (#5779).

The squelch add/remove word is 1 for add or 0 for remove in the client UI.
The name-based character command passes target ID zero (`0x57CD20`,
`0x57CE40`). The writers copy the argument words as supplied. The commands
without arguments list the cached database locally through `DoSquelchQuery`
or `DoGlobalSquelchQuery`. There is no outbound list request.

### Corpse consent and permits

`/consent clear` and `/consent who` send header-only actions. `/consent remove`
removes another player's grant from your list. `/permit add` and `/permit remove`
give or revoke access to your corpse. Retail joins the remaining name words
with single spaces and strips leading plus signs before packing the name. It
preserves case and literal double quotes. The server owns the list and replies
through the existing chat stream.

`/consent on` and `/consent off` use the existing immediate Character Option
16 (primary word bit 19), so only a changed value sends action `0x0005`.
Retail prints the local status even when the value already matches. Those
two commands and `who` and `clear` ignore trailing words. Unknown subcommands
and missing names show local usage text. Native takes these routes after the
normal Decal offer.
