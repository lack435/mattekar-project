# Native gameplay input in Unreal

The launch backend selects one input route. A retail launch uses the existing
AcBridge input and action mailboxes. In a native launch the input source binds
the normal editor and game controls without opening a retail input mapping.
The chat entry uses the [typed chat routing](#typed-chat-routing) below.

The session queues supported actions only while in world. Its worker owns
the GameAction sequence, starting with LoginComplete and then advancing once
per accepted transport submission. Queue admission does not establish server
acceptance. Closing discards pending commands and text. A fresh worker starts
with a fresh queue and sequence for the new session.

Decoded speech, direct speech, textbox messages and communication errors
from the native server feed its existing UI event consumer. A communication
error without text includes the server's error number. The adapter does not
synthesize an acknowledgement or infer which command an unsolicited server
error belongs to.

`GetMirrorStatus` reports the `gameplayInputRoute` as `native_session` or
`retail_mailbox` and exposes the native queue depth and last transport-submitted
GameAction sequence for diagnostics.

## Original View keyboard

The hosted Original View uses the retail keyboard set with two view controls:
G and F7 both toggle Original View. G replaces retail's Sit binding in this
set, and V sits or stands. Plain V is the nearest free key to G in the
[factory map](../offsets/retail-keymap.md#original-view-toggle-and-sit); Ctrl+V
still pastes text. The temporary binding uses V for Sit instead of the camera
shoulder action inherited from Modern. The player's gamepad bindings carry over.
Leaving Original View restores the player's Remastered bindings, which default
to G and F7 for the toggle in Modern and G for Sit with F7 for the toggle in
Classic.

## Typed chat routing

Retail `ClientCommunicationSystem::OnChatCommand` (VA `0x5821A0`) offers the
line to Decal before dispatch. It converts a leading `/` to `@` at `0x5822B1`
and sends either prefix through `DoCommand` (`0x57EFF0`). `DoCommand` takes
the first word, drops the prefix and trailing commas from the lookup key, and
looks up the key case-insensitively. It invokes a registered handler first,
then tries the legacy channel route (`0x578270`). If neither handles the
line, the call at `0x57F1B1` passes the normalized line to `Event_Talk`
(`0x6A53E0`, GameAction `0x0015`). The fallback preserves command casing and
inner spacing. A help entry with no dispatch handler can fall through. For
example, `/commands` goes out as `@commands`, while `/help` and `/loc` have
handlers and stay off Talk. The `:` and `;` prefixes have a separate path at
`0x5822C7`.

The native worker offers typed commands to Decal through the existing shared
submit path. It then handles its supported client questions and social actions
before processing speech, tell aliases or the Talk fallback. Plain speech and
`/say` (`/s`) use Talk. `/tell Name, message` (`/t`, `/send`, `/whisper`, `/w`)
uses TalkDirectByName. The same aliases accept `@`. Explicit `/say` treats
its arguments as speech even when they start with `@`. The separate retail
routes are identified by the handlers registered by `InitializeCommands`
(`0x5827F0`) and `StartupTurbineChatSystem` (`0x57FCC0`). A legacy channel
name from `ChannelSystem::GetChannelID` (`0x5D0190`) followed by text sends
[legacy channel speech](communication-events.md#legacy-channel-speech). Native General, Trade, LFG,
Roleplay, Society, Olthoi and Allegiance room chat use the
[Turbine Chat transport](turbine-chat.md). Joining or leaving a named room
changes its listening option where the room has one. Recognized routes
without a native handler receive a local refusal. The Talk fallback sends other commands
through the [existing GameAction layout](communication-events.md#outbound)
and leaves authorization to the server. Chat accepts the printable
characters of Windows-1252 (accented letters, curly quotes, the euro sign)
within the existing entry limit, one byte each on the wire as in retail, and
received chat is read the same way. A line with any other character is refused
with a notice and nothing is sent.

An empty `/say` or `/s` requests message text locally. A tell alias without a
recipient before the first comma displays targeted-chat syntax. Both notices
are type `0x1A`. A bare or unknown `/join` or `/leave` room and a bare `/ab`
show one type `0x1A` invalid-command notice. Empty speech on a registered
Turbine Chat room shows that notice twice, from the room handler and command
dispatcher. Neither the speech, tell nor room usage branch sends an action.

### Toggles, aliases and fixed replies

Handlers receive the remaining argument count first.

- `/chat` (`DoChatToggle`, `0x5708A0`) takes exactly one word. `on` sends
  ModifyGlobalSquelch (`0x005B`) with add 0 for type 2 (Speech), and `off`
  sends add 1. Any other word gets "Please specify on or off.", and any other
  count gets "Please specify if you want chat text on or off."
- `/notell` (`DoNoTell`, `0x5709A0`) also takes one word. `off` sends add 0
  for type 3 (Tell), and any other word sends add 1. Another count gets
  "Please specify if you want tells on or off."
- `/friends_add` and `/friends_remove` go to `DoFriendsAdd` and
  `DoFriendsRemove`, as `/friends add` and `remove` do. Without a name they
  reply "You must specify the name of the friend you wish to add." (or
  "remove.").
- An unknown `/friends` word replies "Invalid friends command specified."
- The bare `/friends` and `/friends online` print the friends list at type 0
  (gmFriendsUI `0x48DA40`), one chat line each. An empty list prints "Your
  friends list is empty!". Otherwise the list prints "Your friends:", then
  "  <name> (Online)" for each online friend and "  <name>" for each offline
  one. `online` leaves the offline friends out. If it shows nobody, it prints
  "  You have no friends that are online.". The panel keeps online friends
  first, with each group in `wcscmp` order (`FindSortedInsertPosition`,
  `0x48D650`). Retail sends `/friends old` to the external UI control
  (`Proto_UI::SendFriendsCommand`, `0xF7CD`). Native has no such control, so
  it prints the whole list.
- `/saveui`, `/loadui`, `/saveautoui`, `/loadautoui` and `/lockui` drive
  retail's own UI layout files, and `/render` (`GraphicsOptions::
  HandleRenderOption`, `0x455D50`) sets retail's landscape radius and field
  of view. Original View still runs retail's layout commands. Elsewhere, the
  native chat window turns a bare `/lockui` into the Edit HUD toggle. All the
  other forms print a type 0 line that points at the matching Mattekar
  setting.
- `DoHouse` sends `remove` to `DoHouseBoot`. `boot_all` and `remove_all` send
  Boot Everyone (`0x025F`). `abandon` asks its questions whatever follows it.
- `/die` (`DoDie`, `0x580D60`) asks only without arguments. With arguments it
  replies "Please see @help die for more information on how to use this
  command."
- `/ah` and `/alh` (`DoAllegianceHometown`, `0x56FCE0`) reply "This command
  takes no arguments!" to any argument.
- `DoAllegiance` takes `ch` for `chat`, and `broadcast` or `br` for
  `DoAllegianceBroadcast` (the `/ab` route).
- `/speaker` (`DoSpeaker`) prints "This command is no longer in use, please
  see @allegiance officer." at type 0.

Every reply above is type `0x1A` unless stated otherwise.

### Location readout

`/loc` (also `@loc`) stays local. The retail handler at `0x57B020` reads the
player's current physics position and prints the resolved cell in eight hex
digits, bracketed cell-relative XYZ in meters, then the WXYZ quaternion. All
seven components use six decimal places. The readout uses chat type 0. Extra
arguments or an unresolved cell get a type `0x1A` notice. If the player object
is absent there is no readout. Native reads the player movement snapshot on
the simulation worker and emits the same format through the local chat stream.
Neither the readout nor its refusals encode a network action.

### Travel recall commands

`/lifestone` (`/lif`, `/ls`) and `/marketplace` (`/mar`, `/mp`) use
the same Decal first offer and ordered GameAction queue as other typed
commands. Retail sends each request on queue 3 with three little-endian u32
words and no action body:
`0xF7B1`, the action sequence, and `0x0063` for lifestone (VA `0x6A29B0`)
or `0x028D` for marketplace (VA `0x6A2A40`). Words after the command send
nothing and print the command's `@help` pointer (`0x570A40`, `0x570AB0`).

The server decides whether to begin or interrupt the recall and where it
lands. The native session uses the normal server motion and
[PlayerTeleport](physics-messages.md#0xf751-playerteleport) flow. A submitted
request does not set the portal state, move the player or send LoginComplete
by itself.

### PK Lite and arena commands

These commands use the same Decal offer and queue 3 GameAction envelope as
recalls. The requests have no action body.

| Commands | Action | Retail writer | Local eligibility |
|---|---|---|---|
| `/pklite`, `/pkl` | `0x028F` | `0x6A2210` | Neither full PK nor PK Lite |
| `/pklarena`, `/pla` | `0x0026` | `0x6A2B60` | PK Lite |
| `/pkarena`, `/pka` | `0x0027` | `0x6A2AD0` | Full PK |

Retail checks the local weenie's full PK and PK Lite description bits; without
the weenie it leaves the decision to the server. Native uses those bits when
the local status quality (integer 134) is absent and uses the server's current
quality otherwise. ACE changes the status through public integer update
`0x02CE`. The command itself neither sets PK status nor starts a teleport.
Extra arguments produce a local screen notice and an ineligible state
produces ordinary local chat. Bare WeenieError `0x0508` confirms PK Lite and
`0x055D` reports that the arena command is unavailable in the Training
Academy. Both appear in normal chat.

### Local chat commands

`/version`, `/emotes`, `/help` (`/?`), `/endurance` and `/corpse` (`/cor`)
are answered in the chat window and send nothing, as stock does for normal
player accounts. The commands are compared with stock on ACE.
- `/corpse` and `/cor` (`DoCorpse`, `0x578FF0`) ignore arguments. They read
  position quality `0x0E` (last outside death) from the current player's
  description. ACE sends the position as a private quality update (`0x02DB`)
  on an outdoor death. An indoor death leaves this record intact. The login
  PlayerDescription restores it on relog. The command prints a type-0 line
  with the stored outdoor cell's map coordinates (north/south first, one
  decimal), or a type-0 no-record notice. It does not track corpse objects or
  derive a cell from the saved local XYZ.
- `/version` (`DoVersion`, `0x57EEC0`):
  - With arguments, it prints the screen notice "Unexpected arguments to
    @version" (type `0x1A`).
  - Otherwise it prints "Using Turbine Chat." when
    `CCommunicationSystem::IsUsingTurbineChat` (`0x556ED0`) holds, then
    "Client version %s", both type 0. Native reads the first from the character
    list's Turbine chat flag. Its version is the release the host names on the
    game's command line (`-MattekarRelease`, `-MattekarChannel`, the values that
    tag crash reports): "Client version Mattekar 0.12.3 (stable)", or
    "development build" without them.
  - Stock then sends the server-version request (`0x547610`) only for a PSR role
    (`0x57B9F0`); native never sends it.
- `/emotes` prints one type-0 line, ignoring any arguments: "Standard Emotes:",
  the asterisk note, then the poses separated by "; ". Stock's list is a fixed
  help string. Native lists every alias the DAT's chat-pose table
  (`0x0E000007`) can play, in lower case and alphabetical order, so the list
  matches what a chat line can use. When the table cannot be read, one local
  line says so.
- `/help` and `/?` print stock's note on the slash and at prefixes, then one line:
  - With no topic, that line is "Available help:" and the topic index, ending
    with `@help commands`.
  - With a topic or command name, it is "For more information, type @help
    <command>." and the matching entries. `/help commands` lists every entry.
  - An unknown topic prints only "Unknown command" (type `0x1A`).
  - The topic is the first word, without a leading `@` or `/`.
  - The guide's entries are Mattekar's own descriptions of the commands the
    native client takes. A test checks that each entry's example is handled by a
    native parser, not refused or passed to the server.
  - A bare `/commands` remains stock's help-only record and falls through to
    Talk.
- `/endurance` prints one type-0 explanation of Endurance, ignoring arguments.
  Native uses authored text covering health recovery, attack and evade stamina,
  drain resistance and natural resistance. The guide lists the command under
  status. The server owns the exact bonuses and spell interactions.
  [Betrayal patch letter](https://www.bartleskeet.com/archives/acpedia/site/m/Announcements_-_2002-04_-_Betrayal.html)
  [Heart of Woe patch notes](https://www.bartleskeet.com/archives/acpedia/site/m/Announcements_-_2003-06_-_Heart_of_Woe.html)

## Chat scripts

`/loadfile <name>` (#5983) is retail's `DoLoadFile` (`0x5826F0`), sending
nothing to the server:

- With no name it prints "You must provide a file name." (type `0x1A`).
- Stock opens the name with `fopen(name, "rt")` from its working folder, the
  AC install (`0x582590`); a failure prints "Cannot open file <name>" (type
  `0x1A`). The name is the command's words rejoined with single spaces.
- For each line (`fgets`, 0x400 bytes at most) it applies
  `MakeLoadFileVariableSubstitutions` (`0x581450`): the line feed goes and
  `%DATE%` becomes the local date as `strftime("%Y-%m-%d-%a")`
  ("2026-12-01-Tue"). It echoes the line (type 0), then runs it as typed chat
  through `OnChatCommand` (`0x5821A0`), Decal first. A script line that is
  itself `/loadfile` runs that file to its end before the next line.

Native:

- The session hands the command to the chat domain, which reads the file and
  runs one line a frame through the chat entry's own submission, so Decal still
  sees each line first.
- A relative name resolves in the player's AC folder (the native DAT folder) and
  may not climb out of it. A full path is read only inside the AC folder or the
  player's documents; anything else is "Cannot open file". The check applies to
  the name as written and to where it really is, with links and junctions
  followed. A file over 1 MiB is not read.
- A line longer than 1023 characters runs as 1023-character pieces, as stock's
  `fgets` reads it.
- A `/loadfile` line holds the script until its request comes back (2 s at
  most), so the file it loads runs in its place, as stock's does. A request that
  fails (no name, cannot open) releases it at once.
- Retail recurses without limit, so a script that loads itself never ends.
  Native refuses a file already running in the same chain ("<name> is already
  running."). It stops a chain after 1000 lines ("The chat script stopped
  after 1000 lines.").
- Blank lines are skipped. Stock would echo them and send nothing.
- Known gap: the commands a chat window's own entry answers (`/clear`,
  `/title` and the window layout commands) act on that window, so a script
  line does not reach them.

`/log [name]` (#5984) reaches the same chat domain request with the rest of the
line as typed, and its name follows the same folder rule. What it writes is in
[ui-chat.md](ui-chat.md), "Logging chat to a file".

## Movement keys

Held movement keys reach the worker every frame as one button set. The keys
retail acts on once per press go through the gameplay queue instead (#5767,
#5771), and the worker applies them on its movement frame:

- Autorun (`move.autorun`) toggles the worker's run lock, as
  `CommandInterpreter::ToggleAutoRun` (`0x6B4C00`) does through `SetAutoRun`
  (`0x6B5790`). Each change posts retail's `AutoRun ON` / `AutoRun OFF` notice
  (type `0x1A`). A new forward or backward press, Stop, a teleport and the
  server taking the player's movement end it. That last one is
  `CommandInterpreter::LoseControlToServer` (`0x6B40B0`) calling
  `SetAutoRun(0, 0)`. It happens on a movement that is not autonomous, such as
  the move-to of a use from a distance, which the core counts in
  `FPlayerMovementSnapshot::ServerTakeovers` (#5803). A Decal plugin's autorun
  request runs alongside it.
- Stop (`move.stop`) ends autorun, and the movement keys held at that moment
  stop moving the player until each is released and pressed again, as retail's
  `StopCompletely` empties its command lists.
- Sit (`combat.sit`), Ready, Crouch and Sleep (`posture.*`) hold retail's stance
  commands `0x41000013`, `0x41000003`, `0x41000012` and `0x41000014`. Sit toggles
  back to Ready. Like `CMotionInterp::DoMotion`, the core refuses a stance other
  than Ready outside the peace style (`0x8000003D`), and refuses any stance while
  airborne or waiting on a teleport. Movement stands the player back up.

## Animated emotes

Retail's Emotes key bindings reach `ACCmdInterp::SetMotion` (`0x58C140`).
The binding id selects a character motion. The key release does not send a
second action. Text emotes use the chat route.

| Binding | Retail action | Motion |
| --- | --- | --- |
| Cheer | `0x100000A2` | `0x1300004C` |
| Cry | `0x100000A7` | `0x1300007F` |
| Laugh | `0x100000B2` | `0x13000080` |
| Point | `0x100000BE` | `0x430000F0` |
| Wave | `0x100000E5` | `0x13000087` |

Point enters a held forward state without a queued action. Pressing Point
again leaves it active. A movement press or Stand Ready replaces it. The stock
Wave, Laugh, Cry and Cheer keys play one-shot DAT motions. The existing direct
animation request also accepts the verified Nod motion `0x13000083`.

Installed [chat poses](communication-events.md#text-and-soul-emotes)
use the same movement path. A held pose replaces the forward lane and
stays there until movement or Ready replaces it. One-shot poses use
the same autonomous action entries as the emote keys.

An accepted one-shot uses `StopCompletely` before appending the action. Stock
Wave replaces Walking, Sitting, Crouch and Sleep with Ready. Locomotion pressed
after a one-shot can replace Ready while the queued animation finishes. The
stock combat control issued no Wave action. `CMotionInterp::DoMotion` rejects
the social motions outside peace style and refuses a new one-shot when six
actions are pending. One-shots also need walkable contact.

The stock sender first reports the neutral movement state, then reports
`MoveToState` (`0xF61C`) with the action appended. The entry contains the
low 16-bit motion index, an incrementing 15-bit stamp, the autonomous bit
and speed 1. Later motion reports retain the action while it is queued. The
sequence drops it after its link completes, without a release action. See
[the motion codec](motion-messages.md#rawmotionstate) for the wire representation.
