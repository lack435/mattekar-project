# Social actions

Addresses are VAs in the 2015 retail client. All requests below are
[GameActions](physics-messages.md#0xf7b1-gameaction-envelope) on the
character's game queue. Fields below begin at byte 12 and are little-endian.
Text uses the narrow [packed-text layout](login-messages.md#packed-text)
with padding to the next four-byte boundary. The builders do not add an
extra byte when the payload is already aligned.

## Fellowship

| Action | Type | Payload | Retail builder |
|---|---|---|---|
| Create | 0x00A2 | packed name, u32 share-XP (0/1) | `0x6A7700` |
| Quit or disband | 0x00A3 | u32 disband (0 for quit, 1 for disband) | `0x6A7140` |
| Dismiss | 0x00A4 | u32 fellow ID | `0x6A7070` |
| Recruit | 0x00A5 | u32 selected player ID | `0x6A7210` |
| Request updates | 0x00A6 | i32 request value | `0x6A72E0` |
| Assign leader | 0x0290 | u32 fellow ID | `0x6A6ED0` |
| Change openness | 0x0291 | u32 open (0/1) | `0x6A6FA0` |
| Share-XP preference | 0x0005 | u32 option 15, u32 enabled (0/1) | `0x6A2330` |

These are the decisions for an ordinary retail UI action. The wire builders
have no membership or authorization predicates.

- Create is available on the panel for a character with no fellowship. An
  empty input disables the button (`0x4904A0`). The handler (`0x48FA10`)
  formats the narrow text with the character-name formatter (`0x5BE6A0`)
  and sends even if formatting removed everything. The core accepts up to
  32 bytes at this entry point, the formatter's supported input width.
  Formatting strips trailing spaces before filtering. It keeps ASCII
  letters, single internal spaces, apostrophes next to a letter and
  hyphens following a letter and followed by a letter or hyphen. The
  separator tests use adjacent input bytes, including bytes >= 128 as
  letter neighbors, even though only ASCII letters survive the filter.
  It uppercases the initial letter, lowercases ordinary later letters,
  preserves the original case immediately after a separator and after a
  De/Di/Du/Fitz/Le/La/Mac/Mc/Von/Van prefix at a word start.
  A complete run consisting of uppercase I, V and X keeps its capitalization.
- Recruit uses the current world selection. The fellow panel's button
  requires leadership or an open fellowship, a resolved player object
  outside the local roster, and fewer than nine fellows (`0x48E9A0`,
  `0x5BA1B0`). The click handler (`0x48E810`) checks for a fellowship,
  resolved player and a target outside the roster. Selecting yourself
  in the panel produces the separate self-recruit refusal. Distance,
  the target's membership elsewhere and consent are enforced by the
  server. Its invite uses type 4
  [confirmation](confirmation-events.md), with a separate request context.
- Dismiss and assign leader require the leader's controls and a selected
  roster member other than self. The handlers (`0x48E750`, `0x48F4C0`)
  check the target against the fellowship table and exclude self. The
  selected fellow need not be a nearby resolved world object.
- Quit is available to any member. A quitting leader first assigns the
  first other fellow in retail's bucket and chain iteration order
  (`0x5BA340`), if there is one, then sends quit using the next sequence.
  The lowest occupied bucket with a nonleader wins. For collisions, the
  panel's two copies of the unpacked table reverse the original wire order.
  New members are inserted at the start of the game system's bucket and
  copied to the end of the panel's bucket.
  Disband is leader-only and sends quit with the disband word set. The
  openness button is leader-only and flips the panel's open flag immediately
  before sending. The next full update can replace that displayed flag.
- The Share XP checkbox changes bit 18 of the first local player-options
  word and raises option 15 only on a change (`0x5D3F30`, `0x5D3F40`).
  The change callback (`0x59B8F0`) sends the new value.
  Create reads that preference. This action sets the character preference.
  The fellowship profile separately supplies the group's share-XP and
  even-split values. There is no fellowship level-difference check in
  these send paths.

The [fellowship events](social-events.md#fellowship-profile) provide the
resulting roster, leader and settings. The full update replaces the
profile and announces a changed leader (`0x56A160`). Disband clears the
fellowship. Quit and dismiss remove the indicated member; for the local
character they clear the group (`0x56AC30`, `0x56ACC0`). Sending neither
adds a recruit nor removes a member in advance.

## Allegiance

| Action | Type | Payload | Retail builder |
|---|---|---|---|
| Swear | 0x001D | u32 prospective patron ID | `0x6A80F0` |
| Break with patron or kick selected vassal | 0x001E | u32 related character ID | `0x6A78E0` |
| Request profile updates | 0x001F | u32 request value (1 to request, 0 on close) | `0x6A81C0` |
| Query name | 0x0030 | empty | `0x6A7F40` |
| Clear name | 0x0031 | empty | `0x6A79B0` |
| Set name | 0x0033 | packed name | `0x6A8B20` |
| Set officer | 0x003B | packed character name, u32 officer level | `0x6A8BE0` |
| Set officer title | 0x003C | u32 title index, packed title | `0x6A8CE0` |
| List officer titles | 0x003D | empty | `0x6A7E20` |
| Clear officer titles | 0x003E | empty | `0x6A7A40` |
| Change or query lock and approved vassals | 0x003F | u32 selector | `0x6A7CC0` |
| Set approved vassal | 0x0040 | packed character name | `0x6A8A60` |
| Gag or ungag allegiance chat | 0x0041 | packed character name, u32 enabled (1/0) | `0x6A8620` |
| Allegiance house action | 0x0042 | u32 selector (below) | `0x6A7BF0` |
| Set MOTD | 0x0254 | packed message | `0x6A8DD0` |
| Query MOTD | 0x0255 | empty | `0x6A7FD0` |
| Clear MOTD | 0x0256 | empty | `0x6A7B60` |
| Break by name | 0x0277 | packed character name, u32 account-wide (0/1) | `0x6A87E0` |
| Query member info | 0x027B | packed character name | `0x6A8720` |
| Kick from allegiance chat | 0x02A0 | packed character name, packed reason | `0x6A8540` |
| Add ban | 0x02A1 | packed character name | `0x6A8480` |
| Remove ban | 0x02A2 | packed character name | `0x6A88E0` |
| List bans | 0x02A3 | empty | `0x6A7D90` |
| Remove officer | 0x02A5 | packed character name | `0x6A89A0` |
| List officers | 0x02A6 | empty | `0x6A7EB0` |
| Clear officers | 0x02A7 | empty | `0x6A7AD0` |
| Recall allegiance hometown | 0x02AB | empty | `0x6A8060` |

The swear button (`0x490BC0`) requires no current patron, a nonzero world
selection other than self, a resolved player object and no entry for the
selected ID in the local allegiance profile. The confirmation dialog
(`0x492A90`) requires a nonempty target name and no existing swear dialog.
It remembers the chosen ID. Yes sends the remembered ID, even when the
world selection subsequently changes; no sends nothing. The server may
send a type-1 confirmation to the prospective patron. That answer uses the
normal confirmation response with the server's context.

Break requires a current patron with a nonempty name and no break dialog
already open (`0x490CB0`, `0x492ED0`). On yes it queries the current
patron again (`0x490D70`); the callback can send ID zero if the patron
disappeared while the dialog was open. Kick uses the selected vassal's
profile entry and nonempty name (`0x4930F0`), and remembers its ID up to
confirmation (`0x490DE0`). Neither break action needs world selection
or a resolved world object. The boot command (`0x57BCC0`) takes a name
instead and extracts its optional account-wide flag before sending.
The local swear, break and kick gates do not
calculate distance, character level or allegiance rank. The server
validates range, ranks, hierarchy and eligibility.

The name command (`0x577A50`) queries with no args, clears for the clear
subcommand, and joins the parsed set arguments with outer quotes trimmed.
These are text handling rules. The name, officer, officer-title and MOTD
builders do not test claimant rank, office availability or text policy.
The officer command accepts levels 1 through 3 and a nonempty target name
(`0x5776D1` through `0x577753`). Officer-title indices also run from
1 through 3 (`0x57797C` through `0x5779B0`). These are command argument
bounds. The officer level is separate from a character's allegiance rank.

`/allegiance ban add <name>` and `/allegiance ban remove <name>` also
accept the `/all` alias. The retail parser collects a character name
after the subcommand. A missing name produces a local type `0x1A` notice
and sends no action. Both writers use queue 3 with the standard 12-byte
action header and packed name. The observed eight-byte name used a
two-byte length and two padding bytes, for a 24-byte action.

The server decides whether the caller has authority and whether the account
can join the allegiance. A generated monarch's add and remove both returned
type `0x00` system text. A list request showed the target after add and an
empty list after remove. The target's oath was refused while banned and
reached the monarch's confirmation prompt after removal.
An ordinary vassal's remove request returned the same type `0x00` authority
refusal in stock and native and left the target on the list.

`/allegiance ban list` (also `/all ban list`) selects the header-only list
writer from the `list` token and discards trailing text.
`/alh`, `/ah`, `/allegiance hometown` and
`/allegiance ho` request recall to the allegiance hometown bindstone.
Stock refuses arguments to standalone `/alh` and ignores trailing
text after `/allegiance hometown`. In Sanamar, each
writer sent only the 12-byte action header. Stock sent both requests
without a local allegiance. ACE returned the no-allegiance notice for
the list in both clients. Native logged the solo recall refusal as
communication error `0x055D`. Stock displays "You must exit the Training
Academy before that command will be available to you." as type `0x00`
chat text. The server decides whether to list bans or begin recall.

The house command (`DoAllegianceHouse`, `0x56FD40`) is `@allegiance house`; the allegiance command
(`DoAllegiance`, `0x57E2B0`) hands it the words after `house`. With fewer than two words it sends
Allegiance house action with selector 1 (status). Otherwise it compares the first two words without
case (`PStringBase::cmpconst` with case off):

| Words | Selector |
|---|---|
| (none, or one word) | 1, status |
| `guest open` | 2 |
| `guest close` | 3 |
| `storage open` | 4 |
| `storage close` | 5 |

Any other pair sends nothing, and the allegiance command then prints "Please see @help Allegiance for
more information on how to use this command." (chat type 0x1A, local). The builder writes the
envelope, 0x0042 and the selector word: 16 bytes. The client checks neither rank nor property; the
server answers for the allegiance's house.

The stock `/allegiance lock` and `/all lock` commands select the action
from the first word after `lock`. A bare `lock` queries status.

| Form | Selector in 0x003F |
|---|---:|
| `lock off` | 1 |
| `lock on` | 2 |
| `lock toggle` | 3 |
| `lock` or `lock check` | 4 |
| `lock bypass` | 5 |
| `lock bypass clear` | 6 |

Each selector follows the ordered action header as a little-endian u32
(16 bytes total). Stock `lock check` still sends selector 4 with trailing
text. An unknown selector word produces local help without a send.
`lock bypass <name>` uses `0x0040`. The packed field has a u16 byte
length, the name bytes and zero padding to the next four-byte boundary.
Stock preserves the supplied case and includes literal quotes when
present. On ACE, the stock monarch approved the same generated character
with both uppercase and mixed-case names. ACE rejected the quoted name.
The server owns lock state, the approved list, permissions and the
effect on later swear requests. The stock results were type-0 chat.

`/allegiance chat gag <name>` and `ungag <name>` (also `/all chat`)
send the name followed by enabled 1 or 0 on queue 3. Names are the
remaining tokens joined with one space; quotes remain literal name bytes.
An empty gag/ungag name sends nothing and displays "Please specify an
actual name." as type `0x1A` screen text. Neither writer checks allegiance
membership or moderator rank locally.

`/allegiance chat kick <name>[, <reason>]` uses the first comma as the
delimiter. The joined name prefix is preserved, including a space before
the comma and literal quotes. Only the reason is trimmed at both ends;
later commas stay in the reason. Without a comma the reason is "No reason
given."; a comma with no following text sends an empty reason. Even an
empty kick name reaches the writer. Each string uses the ordinary packed
narrow-text alignment. These rules were observed in stock outbound actions,
including already-aligned strings and empty payloads.

The server decides moderation permissions, time limits and room membership.
Chat kick does not send the allegiance membership-break action `0x0277`.
Native sends these commands through its existing social queue and relies on
normal inbound notices and channel updates, with no optimistic hierarchy
or room-membership mutation.

The client's [allegiance events](social-events.md#allegiance-profile)
replace the profile on update and deliver query data separately. They
carry the changed relationships and profile fields. List and query output
can go to chat. Permission or eligibility failures do not change the
local hierarchy.

### Profile updates and named member queries

The allegiance panel sends `0x001F` with value 1 when its panel initializes,
when it becomes visible and has a player description, and when it receives a
player-description update. The visibility handler (`0x491520`) sends 0 when
the panel closes. The panel also registers for changes to instance-ID
qualities 25 and 26, and its quality callback sends 1. Requests can be sent
without an established allegiance. The profile update replaces the local
profile and ends the pending indicator. The update-aborted event is a
completion without profile replacement. Closing clears the panel's waiting
indicator locally as it sends 0.

`/allegiance info <name>` joins the name arguments and trims outer quotes.
The command refuses an empty name locally and otherwise sends `0x027B`
without checking the local profile, officer level, or character existence.
The server decides whether it can answer. `0x027C` provides a separate query
hierarchy, with the queried character ID preceding that hierarchy. The
receiver (`0x56AF70`) writes ordinary chat lines for the matching subject,
their patron when present, and their direct vassals. It prefixes each
character's name with their resolved rank title when available and appends
` *` when node flags bit 0 is set. A query whose subject is missing from
the returned hierarchy produces no lines and the local profile stays intact.

## Friends

| Action | Type | Payload | Retail builder |
|---|---|---|---|
| Add | 0x0018 | packed character name | `0x6A6B70` |
| Remove | 0x0017 | u32 friend ID | `0x6A65B0` |
| Clear | 0x0025 | empty | `0x6A6520` |

The friends panel and chat command give Add a nonempty name. The UI request
(`0x48D520`) refuses at 100 existing friends. It does not check distance,
duplicates or the target's identity before sending. The server resolves
the name. Remove uses a selected row, or a case-insensitive name lookup
in list order with the leading plus marker trimmed from the stored name
(`0x48DDA0`). A lookup miss sends nothing. Clear sends even for an empty
list and flushes the local list and selection immediately (`0x48E300`).

[FriendsUpdate](login-messages.md#world-info-motd-and-friendsupdate) is
already decoded by the core. The retail UI receiver uses type 0 for list
replacement, 1 for insertion of the first entry, 2 and 3 for removal of
the first entry's ID and name, and 4 to refresh the first entry's displayed online
status (`0x48DFB0`). An empty incremental update does nothing. The type-4
path refreshes the display without replacing the underlying list entry.
