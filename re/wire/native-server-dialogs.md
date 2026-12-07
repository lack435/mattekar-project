# Native gameplay dialogs

The core's [communication decoder](communication-events.md) already reads
the packed popup text in GameEvent 0x0004. The native session admits it
for the entering or active character and publishes an OK-only notice.
The first native snapshot can contain that character's welcome popup.

The [confirmation messages](confirmation-events.md) cover requests 0x0274,
responses 0x0275, and withdrawals 0x0276. The native session publishes
types 2, 3, 6, and 7 through the ServerDialog snapshot. Types 2, 3, and 6
append " Continue?" to the prompt. Type 7 uses the server's text. The
social and crafting owners continue to handle types 1, 4, and 5.

A new question supersedes an older context of its own type. A withdrawal
closes the matching pending question by type and context. The session
validates the epoch and serial of an answer, then rechecks the pending
question before sending a response with the server's type and context.
The prompt closes on a sent answer or a withdrawal. An unsent answer
leaves the prompt open for another attempt. A popup closes locally.

An active Decal sidecar can answer during its existing presentation
grace. A UI prompt becomes visible when the sidecar presents it or that
grace expires. Both response paths use the same pending question.

The ServerDialog model feeds the Mattekar widget and the
[retail dialog host](ui-dialogs.md) on the same snapshot and answer path.
The native snapshot uses the same entry format, with room for the four
server question types, a client question, and one popup. It lives inside
the editor and uses the lobby's current session epoch for replies.

## Client questions

- An uneaten `/die` or `@die` asks for confirmation. Yes sends an empty
  GameAction 0x0279. Retail writes that type at 0x6A2976, after the
  action header and sequence.
- `/house abandon` and `@house abandon` first query the active character's
  ownership (empty GameAction 0x021E, retail routine at 0x6AB960). House
  Data identifies the property by purchase time and position. The player
  must answer Yes twice, and the property must still match at each answer
  before the session sends empty GameAction 0x021F (retail 0x6AB4A6).
  A newer client question supersedes a pending house prompt. The session
  still drains its reply or waits for its timeout before querying again.
- A direct Use of an object with public description flag 0x0400 or
  0x0800 asks before changing player-killer status. Retail checks those
  flags at 0x589B25 and 0x589B42. Yes reuses the ordinary inventory Use
  route and checks the original object's instance timestamp before sending.
- No and Escape dismiss without sending the deferred action. Spell removal
  uses the Magic widget's existing forget confirmation.
