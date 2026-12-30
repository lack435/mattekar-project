# Housing game actions

The outbound [GameAction envelope](physics-messages.md#0xf7b1-gameaction-envelope)
starts with three little-endian u32 words: 0xF7B1, the UI sequence, and the
nested action type. OrderHdr::Pack (0x6B4010) writes the first two words.
The housing builders write the nested type at byte 8 and hand the complete
message to Proto_UI::SendToWeenie (0x5473D0), which uses queue 3.

| Type | Action | Retail builder VA | Body at byte 12 | Total bytes |
|---|---|---|---|---:|
| 0x021C | Buy House | `0x6AB600` | u32 marker id, u32 count, count u32 item ids | 20 + 4 * count |
| 0x021E | Query House | `0x6AB960` | empty | 12 |
| 0x021F | Abandon House | `0x6AB450` | empty | 12 |
| 0x0221 | Rent House | `0x6ABBE0` | u32 marker id, u32 count, count u32 item ids | 20 + 4 * count |
| 0x0245 | Add Guest | `0x6AC1C0` | packed name | variable |
| 0x0246 | Remove Guest | `0x6AC440` | packed name | variable |
| 0x0247 | Set Open House Status | `0x6ABE30` | i32 open status | 16 |
| 0x0249 | Set Guest Storage | `0x6AC340` | packed name, i32 permission | variable |
| 0x024A | Boot Player | `0x6AC280` | packed name | variable |
| 0x024C | Remove All Named Storage | `0x6ABB50` | empty | 12 |
| 0x024D | Request Full Guest List | `0x6ABCD0` | empty | 12 |
| 0x0258 | Query Lord | `0x6AB9F0` | u32 marker object id | 16 |
| 0x025C | Add All Named Storage | `0x6AB4E0` | empty | 12 |
| 0x025E | Remove All Named Guests | `0x6ABAC0` | empty | 12 |
| 0x025F | Boot Everyone | `0x6AB570` | empty | 12 |
| 0x0262 | Recall to House | `0x6ABF00` | empty | 12 |
| 0x0266 | Set Hooks Visible | `0x6ABD60` | i32 visibility | 16 |
| 0x0267 | Set Allegiance Guest | `0x6AB7C0` | i32 permission | 16 |
| 0x0268 | Set Allegiance Storage | `0x6AB890` | i32 permission | 16 |
| 0x0270 | List Available Houses | `0x6AB6F0` | u32 house type | 16 |
| 0x0278 | Recall to Allegiance Mansion | `0x6ABF90` | empty | 12 |

Set Open House Status copies the whole signed word. The usual closed and
open values are 0 and 1; the codec preserves every bit. Query Lord copies
the marker id used by the house transaction UI, including its high bits.
Both one-word bodies leave the cursor four-byte aligned, so neither
builder adds padding.

`@hslist <type>` and `@house available <type>` send List Available Houses.
The stock command handler calls the builder at `0x571445` with 1 for cottage,
2 for villa, 3 for mansion or 4 for apartment. Stock queries for cottages
and apartments sent this action on queue 3 and received Available Houses
(0x0271) on queue 9.

## Stock house commands

`@house` (and its `/house` form) dispatches on its first word. The stock help text lists every
subcommand: `abandon`, `boot`, `guest`, `recall`, `storage`, `open`, `close`, `hooks`,
`mansion_recall`, `alleg_recall` and `available` (see `@hslist` above). The builders above are what each
subcommand sends; the client checks no ownership first, and the server's own text or WeenieError
reports a refusal (ACE's no-house refusal for a player without a house).

`/house recall`, `/house re`, `/hor` and `/hr` send Recall to House (0x0262)
through `DoHouseRecall` (`0x571220`). `/house mansion_recall`, `/house alleg_recall`,
`/house ma`, `/hom` and `/hoa` send Recall to Mansion (0x0278) through
`DoMansionRecall` (`0x571280`). Both handlers refuse any word after the command
with the local House help pointer (type `0x1A`) and send nothing.
Native chat uses the same actions without waiting for a house profile or
refreshing the guest list. The server decides whether the recall can proceed.

`/house open` and `/house close` send Set Open House Status (0x0247), with
1 and 0 respectively. They ignore later words. `/house hooks on|off` sends
Set Hooks Visible (0x0266), with 1 or 0. The setting is case-insensitive,
and later words are ignored. An absent or unknown setting emits the local
House help pointer without sending an action.

`/house boot <name>` (`ClientCommunicationSystem::DoHouseBoot`, `0x57A740`)
joins the remaining words with single spaces and sends Boot Player (0x024A).
Only the complete name `-all`, compared without case, sends Boot Everyone
(0x025F). The word `all` is an ordinary player name. A missing name emits
the local House help pointer. Native uses these same commands and existing
typed housing actions; ownership, permission and the actual boot are decided
by the server.

A bare `/house` or `/hou`, or an unknown first word, emits the local House
help pointer (type `0x1A`). `/hslist` and `/house available` use the first word
after the list verb as the house type and ignore later words. A missing or
unrecognized type emits the local `hslist` help pointer with the same chat
type. Neither help pointer sends an action.

`@house storage` (`ClientCommunicationSystem::DoHouseStorage`, `0x57A330`) takes its next word,
compared without case:

| Word | Sends |
|---|---|
| `add` <name> | Set Guest Storage (0x0249) with permission 1; with the name `-all`, Add All Named Storage (0x025C) |
| `remove` <name> | Set Guest Storage (0x0249) with permission 0; with the name `-all`, Remove All Named Storage (0x024C) |
| `remove_all` | Remove All Named Storage (0x024C) |
| `list` or `show` | Request Full Guest List (0x024D) |
| `add_allegiance` | Set Allegiance Storage (0x0268) with 1 |
| `remove_allegiance` | Set Allegiance Storage (0x0268) with 0 |

The name is the remaining words joined by single spaces (`JoinArgsAsName`); `-all` is compared without
case. An empty name sends nothing and prints "Please specify an actual name." Any other word prints
"Please see @help House for more information on how to use this command". Both lines are local, chat
type 0x1A. Add All Named Storage is for the named guests; the allegiance's storage is its own setting (0x0268). The native session sends these the same way and then reads the
guest list again (0x024D), so the property view follows the server.

`/house guest` uses the same case-insensitive verbs and joined name. Named `add` and
`remove` send Add Guest (0x0245) and Remove Guest (0x0246). `remove_all` sends
Remove All Named Guests (0x025E). `list` and `show` request the full guest list
(0x024D). `add_allegiance` and `remove_allegiance` set allegiance guest access
(0x0267) to 1 and 0. An omitted name gives a local guest-name prompt, and `-all`
only has special meaning in the storage command. Native uses the same guest-list
readback after access changes.

The named builders call the narrow string packer at `0x4FD290`.
Names use [legacy packed text](login-messages.md#packed-text) in
Windows-1252 with alignment to four bytes. The guest storage builder
writes its permission word after the aligned name. Each permission or
visibility builder copies the entire signed word from its argument.

Buy House and Rent House write the marker, then call the same unsigned-word
list packer (`0x48B9F0`). It emits the count and the exact inventory IIDs in
list order. All fields remain four-byte aligned. A live apartment purchase
with two items sent 28 bytes. A partial maintenance payment with one item sent
24 bytes. The authoritative completion is the newer matching House Profile
(`0x021D`), supported by House Data (`0x0225`) for the owner's own property.

The encoders take the sequence from the caller. Retail obtains it from the UI
counter and rolls that counter back on send failure. The codec only writes
bytes. The trace decoder keeps the envelope
and any body field, resets its output on a wrong type or truncation, and
ignores trailing bytes. See [housing events](housing-events.md) for replies.

## Native owned property

A fresh ACE login on the apartment fixture supplied no owned-house snapshot.
Query House (0x021E) returned House Data (0x0225) and a subsequent Request Full
Guest List (0x024D) returned HAR (0x0257). The native session requests
ownership on world entry when it has no ownership snapshot. It requests HAR
once the house is known and invalidates access on a property change.

An access mutation sends its typed action before requesting HAR. The reply
must belong to the current property's request and show the requested bit or
guest change. An unchanged reply schedules another read after 0.5, 1, or 2
seconds because a server save can lag behind the mutation. Unconfirmed changes
settle as indeterminate. A matching structured refusal settles the operation
as failed. Recall and boot settle at dispatch, with the server's outcome in
normal gameplay feedback.

An unanswered HAR read releases its slot after 10 seconds and schedules a
fresh read. HAR carries neither a request ID nor a property ID. For 60 seconds
after a read expires, same-property reads can refresh the displayed access list
but cannot confirm a mutation. A different property's access waits out that
window so a late reply cannot populate its access list during recovery.

Classic GDL sends no HAR. It answers in TextboxString lines of chat type 0:
the public and allegiance settings under `Access:`, the same under `Storage:`,
then the guests and the guests with storage, each a list of indented names or
a line that says it is empty. Nothing follows the last name, so a list that
ends in names counts as whole at the next other line or after 0.5 seconds.
`FAcNativeHousingChatReply` reads them into the same record, with ids made
from the names. Chat leaves out a reply that only the client's own read asked
for. Remove All Guests (0x025E) and Remove All Storage (0x024C) leave the
names there, and a guest's storage outlives Remove Guest (0x0246), so the
native session removes each name from each list instead (#10262).

The hook setting follows the physics state of observed owned empty hooks.
Their public object descriptions carry the owner and hook fields. Ethereal
marks an empty hook. The NoDraw bit (0x20) determines whether it is hidden.
The property model uses newer observed hook visibility to settle a request.

Native abandonment from the Property tab uses the same two client questions
as chat. The worker checks the property identity again at each answer.
The first question is "Do you really want to abandon your house? Any items in
the house (on hooks or in storage) will stay with the house, and you will lose
access to them." The second is "Are you absolutely certain you wish to abandon
your house? Click yes only if you are sure!" These are the stock literals from
DoHouseAbandon and HouseAbandonDialogCallback_First (`0x580F50`), used in both
native views.
Cancelling either question clears the request. After the final confirmation,
a newer explicit no-house event (0x0226) settles the ownership change.
