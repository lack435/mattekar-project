# Native RynthLink client

RynthCore's plugins (RynthAi first) run in **RynthHost** (`rynth-host`), a separate program their
author ships. A game client connects to it over **RynthLink**, the author's local protocol:
[tombohar/RynthLink](https://github.com/tombohar/RynthLink) `SPEC.md` (protocol 1, draft 0.5, MIT).
The native session is such a client (ADR 0059 section 5; issue #7629). Mattekar ships nothing of Rynth's.

## Turning it on

The native lobby's Play page and character select both offer **Load RynthCore plugins** on
Windows (including Wine) when the `Path` value at `HKCU\Software\RynthCore\RynthHost` points to
an existing file. Character select is where a launcher login (ThwargLaunch), which skips the
lobby, turns it on. Both show the one saved choice, off by default. If the registration or file
goes away, the choice is hidden and its saved value is inactive.

With the choice on, each native login starts the registered executable with `--ensure`, without
a window or a wait. RynthHost keeps one instance per session and exits after its last client
leaves. Mattekar logs the launch or failure and continues logging in. The link retries every
5 s, so a manually started host can still connect.

Wherever RynthHost is installed, the session opens its link at login even with the choice off:
the link keeps the login history but does not connect. Ticking the choice at character select
starts RynthHost and lets the link connect at once (it hears the login so far, as any pre-world
connection does); unticking it closes the connection.

To enable the link for a manually started host even when the lobby choice is hidden, launch with
`-MattekarRynthLink` or set `ac.Native.RynthLink 1` in the console.

## Connection

- `FAcNativeRynthLink` (`AcClientNative`, transport thread only) reads
  `%LOCALAPPDATA%\RynthCore\link.json` (`{"port":N,"token":"..."}`) at each attempt and connects to
  `127.0.0.1:port` without blocking (a stale file costs at most a 2 s connect timeout, never a
  stall). It sends `HELLO`: protocol 1, the token, `client` `Mattekar`, the account name, the DAT
  folder, the capabilities `select`, `own_actions`, `action_results`, `replay`, `move`, `jump`, `ui`, `draw3d` and `coordinate_click`,
  `plugins` (the optional plugins to run, below), and `units` (`"metric"`, additive to draft 0.5: Mattekar
  always uses metric distances).
- `HELLO_ACK` makes it ready and carries the command prefixes, Rynth's `features`, and (0.5) `plugins`,
  what runs for this client, and `optionalPlugins`, what it could also ask for; the log lists both. A
  different protocol number closes the connection.
- A dropped connection, a malformed frame (length 0 or over 16 MiB), or more than 32 MiB queued
  for a Rynth that stopped reading closes it; the link tries again 5 s later. Unknown frame types
  are ignored.
- Every connection starts Rynth's plugins as at a new login. After three connections in a row that end
  within 30 s the link stops and says so in chat (#9815); the next world entry, or Load RynthCore
  turned off and on, tries again.
- The framing and binary bodies are `AcCore::RynthLink` (`AcClientCore`, tested by
  `rynth_link_test`); the connection by `Mattekar.NativeCore.RynthLink.*` against a fake Rynth.

## Plugins

RynthHost always runs the bot (RynthAi and RynthNav); every other plugin of the suite runs only for a
client that names it in HELLO's `plugins` (SPEC.md "Optional plugins"). `ac.Native.RynthPlugins` is the
list the next login asks for, comma-separated: by default EhRadar, RynthChat, RynthDefective,
RynthInventory, RynthLua, RynthNet, RynthOracle, RynthRadar, RynthSort, RynthTracker and RynthVision
(which needs `draw3d`); empty asks for the bot alone (and leaves `plugins` out). A name this RynthHost
lacks is ignored, so the radar is named both as EhRadar (RynthCore 2026.12.16.3) and as RynthRadar (its
name from the next release). The player takes one away with `/rynth off NAME` (`/rynth` lists
them, `/rynth on NAME` brings one back): RynthHost keeps that per account, and `/rynth` and each running
plugin's words (`/rsort`, `/lua`, `/ro`, ...) arrive in `commandPrefixes`, so typed lines reach it as
`COMMAND`s like `/ra`.

## What the session sends

| Frame | When |
|---|---|
| `SERVER_MESSAGE` | Every inbound game message, opcode first, before the session handles it (beside the Decal ring's record). Also an `InventoryRemoveObject` (`0x0024`, the object's id) the session makes when it forgets an object that stayed out of sight for 31 s, as retail does after 25 s: the server forgot it too and sends no delete when it later decays (#8615). |
| `OWN_ACTION` | Every game action (`0xF7B1`) the session sends, as action type and payload, except a use or cast sent inside one of Rynth's actions (Rynth counts its own busy). |
| `POSE` | The player's position and ground flag: every 0.1 s while it changes, every 1 s while it does not. In the world only. |
| `SERVER_TIME` | Local time plus the transport's server clock offset, once Rynth accepted the hello: at once when ready, at once on each server time re-sync, and once a second between syncs. |
| `SELECTION` | The selected object when it changes, and at each new connection. In the world only. |
| `CAMERA` | The view-projection Rynth puts its labels with, as it changes (at most 30 a second), and to each new connection. In the world only. |
| `COORDINATE_CLICK` | Frame `0x0F`, 16 bytes (`<2d`: IEEE 754 little-endian `f64` NS then EW, with S and W negative, e.g. `61.4S, 82.5E` -> `-61.4, 82.5`). Sent when the player clicks a map coordinate link in native chat. |
| `COMMAND` | A typed line whose first word is one of Rynth's prefixes (ASCII case-insensitive, then the end or a space). When the Decal sidecar runs, its plugins are offered the line first and Rynth gets it only if none ate it; without the sidecar it goes straight to Rynth. Never to the server. |

**Late attach.** The link keeps the session's history in the compacted replay log Decal's late
attach uses (`AcCore::FDecalReplayLog`, rules in
[native-decal-actions.md](native-decal-actions.md) "Late attach: the replay log"): the records that
define the current state, in order, fed every inbound message and every message the session sends
(its rules read EnterWorld and the like; only inbound records are ever sent to Rynth). A
CharacterList starts it over. It is bounded at 16 MiB; past that it overflows until the next
CharacterList.

- A Rynth that connects **before world entry** gets the inbound history right after `HELLO`, as the
  login so far, then live traffic (no markers).
- A Rynth that connects **in the world** gets nothing old until its `HELLO_ACK`. If the ack lists the
  `replay` feature: `REPLAY_BEGIN`, the inbound history as `SERVER_MESSAGE`s, `REPLAY_END`, then
  live traffic. Server messages that arrive before the ack go into the history and reach Rynth in
  the replay, so nothing is sent twice or out of order. Without the feature, or with an overflowed
  history, Rynth gets live traffic only and asks for a relog.
- Pose, selection and own actions are not held for the replay: Rynth keeps a pose that
  comes before the player's object. Server time waits for `HELLO_ACK` and goes out once ready
  (after the replay on a late attach).

## What Rynth asks for

| Frame | Native behavior |
|---|---|
| `PRINT` | Each line is shown in chat with Rynth's chat type. If the game stalls for so long that events are lost, plugin lines go before the player's own (#9330). |
| `SELECT` | Selects the object, as a click does (an unknown object clears the selection). |
| `SEND_ACTION`, `SEND_ACTION_TRACKED` | Run through the session's typed operations (below). A tracked one is answered with `ACTION_RESULT`: accepted, busy or refused, code 0. |
| `KEY`, `AUTORUN`, `STOP`, `FACE`, `JUMP` | Rynth's held keys, beside the player's (below). |
| `UI_TEXTURE`, `UI_FRAME` | Rynth's panels, drawn over the HUD (below). |
| `DRAW3D` | Rynth's shapes, drawn in the world (below). |

## Quest list replies

RynthAi sends `@myquests` by itself at each login and on its own timer, and the protocol has no way for a plugin to
hide a server line (RynthOracle's `hideOwnQuestReplies` has no effect over the link). So the session keeps that reply out
of chat itself (`FAcNativeQuestListFilter`, #9821). Only the reply's own lines count: a quest line, the empty list, and
the "not enabled" and "only once every" answers, the same text on ACE and GDL. Decal plugins still see them.

The lines carry no request id, so it goes by time, and in doubt the list shows:

- A Rynth request hides a reply that begins within 15 s, until no line of it came for 2 s.
- The player asking shows every list for 30 s, and at once the lines hidden so far of a reply still coming in. That is a
  typed `/myquests` or `@myquests`, any typed line that goes to Rynth (`/ra myquests`), a click or key in Rynth's
  windows, or a Decal plugin's `/myquests` within 10 s of the player typing a line, using a Decal plugin's window or
  pressing a key its hotkeys see.
- A Decal plugin's request with no such input before it (UtilityBelt's at login) neither hides nor shows anything.

RynthOracle lists `/myquests` as a command prefix only to notice it; Rynth answers it with "not a Rynth command". A typed
one goes to the server.

## Actions

Each of the 22 types in SPEC.md "Action types", and the 18 that Rynth sends and draft 0.5
does not list (drop `0x001B`, the advancement actions `0x0044`-`0x0047`, the five recalls, and the vendor and trade actions), is decoded and checked in `AcCore::RynthLink::DecodeAction`
(exact payload size, values in range); any other type or a bad payload is refused, never sent raw, and the log names each such type once per connection.
Only in the world, and not while logging off. Each maps onto what the player's own input does, and
runs at once on the transport thread: its game action, if any, is sent inside the call, so accepted
means sent to the server, as the spec says. Chat and the recalls are the exception: they join the gameplay queue in
order behind the player's lines and are answered when queued (they are sent unless the session closes; a full queue is busy).
The combat bar holds an attack or a stance change until the character is ready for it: a tracked
one is answered when it is sent, or refused when the bar drops it unsent (it allows 8 s for a stance
and 15 s for an attack). A Talk starting with `@` runs as the player's typed command does: here when the retail client
runs it itself, else on the server.

| Actions | Native operation |
|---|---|
| Use, use with target, put in container, split to container, get and wield, merge, give, drop, stop viewing contents | The inventory route: held as `RequestInventory` holds the player's (one item action at a time, so one behind another is busy), then planned and sent by `SendInventory`. A use or move the plan refuses is refused; one that is not ready (the use pacing, a move while attacking) is busy. During a shot or swing of our own, a plain use of a carried item (a potion, a one-click healing kit) is held until the server says the attack ended (at most 10 s, when an attack that never ends is given up), since Rynth asks again only after 3.5 s; asking for the same item again meanwhile is busy; a use with target goes out at once, as RynthHost's direct call of `Event_UseWithTargetEvent` does in the retail client (#9623). Rynth counts a use busy until a UseDone (`0x01C7`), and the server sends none for a use that goes out as a move or a wield (an item on the ground is picked up), so the session sends Rynth alone one with no error when that action completes, fails or times out (#9334), and when a use that did go out is still unanswered at the item timeout (#9533). A use with target goes out at once, as a Decal plugin's does (but the plugin's use of a carried item waits for our own shot or swing to end), also where the player's own click asks locally first (salvage with the crafting chance dialog off, an empty mana stone): retail asks there only when the player picks the target with the cursor. With "Use Crafting Chance of Success Dialog" on, the server asks its chance question, which Rynth can answer (`0x0275`) or the player on screen; with no answer in 30 seconds the session answers no. ACE sends the UseDone with that question, not after the answer. While a crafting question is up, another use with target is busy. A move of a worn item into the pack behind another item action is not busy: it is held and sent when that settles, for at most 3.5 s, since RynthHost empties both hands for a two-handed weapon with two moves in one go, asks once, and gives the swap up after 4 s (#9569). A drop (`0x001B`, the item id) drops the whole stack. A refusal repeated for the same action, item, target and reason is shown on screen and logged once per run (the log adds a count); a busy one is only logged (#9333). So are refused casts, and vendor and trade actions in the log. |
| Cast, targeted or not | `SendSpellCast`: the spell table checks, then the cast. |
| Melee and missile attack | The combat bar: Rynth's power, then a press and release at its height, and the bar's step at once. Refused outside the matching stance and with the advanced combat interface on. The target becomes the selection (the ordinary interface attacks what is selected). |
| Cancel attack, change combat mode | The combat bar's cancel (refused when there is nothing to cancel); the stance request (busy while a change is pending, refused when already in it). |
| Talk, tell, emote, soul emote | A chat command straight into the gameplay queue (Latin-1 text), not offered to Rynth or Decal. Only a Talk starting with `@` is parsed as a typed line: RynthHost sends a plugin's `/house recall` as a Talk of `@house recall`, and retail's own commands are the client's to run (#9569). Any other `@` line goes to the server as that Talk. |
| Recall to the lifestone (`0x0063`), house (`0x0262`), mansion (`0x0278`), marketplace (`0x028D`) or allegiance hometown (`0x02AB`) | No payload. The player's own command (`/lifestone`, `/marketplace`, `/house recall`, `/house mansion_recall`, `/allegiance hometown`) through `SubmitChatCommand`. Accepted means asked: the server decides whether the recall starts, and its refusal comes as its usual message. |
| Identify | An appraisal (`SendAppraise`). |
| Query health | Accepted for the selection, which the session already queries; refused for anything else, which would take the server's one health target from it. |
| Answer a confirmation | The same answer path as a Decal plugin's (social, crafting, then the server's question). |
| Raise vital, attribute or skill (`0x0044`-`0x0046`), train skill (`0x0047`) | `RunRynthAdvance`: target id, then XP or skill credits ([character-advancement.md](character-advancement.md)). It takes the character sheet's one pending slot, so either one is busy while the other's is in flight, until the target advances or 10 s pass. Any XP amount goes as sent, not only one point's cost. Refused for an unknown target, an untrained skill's raise, a stat at its cap, a trained skill's train, or more than the character has. |
| Vendor buy (`0x005F`), sell (`0x0060`) | The vendor id, a line count, then an amount and an item id per line; a buy ends with the vendor's currency class (0 for pyreals). `RunRynthVendor` quotes and checks the lines as a Decal plugin's list and sends them through `SendVendor`, beside the vendor window's lists: what the player has picked stays, and the window stays open. Refused when that vendor is not open in the client, a line does not fit its stock, the purse or a whole stack, or the player has the item up for sale. Busy while an item action, or a use still awaiting its UseDone, is in flight, and while attacking. |
| Trade open (`0x01F6`), add (`0x01F8`), accept (`0x01FA`), decline (`0x01FB`), reset (`0x0204`), close (`0x01F7`) | Open takes the player's id and goes through the trade window's own request. The others are a Decal plugin's operations, so several adds can go in a row, and are refused with no trade open. Add takes the item and a slot, which is not used. Accept carries the game's Trade object (partner, stamp, stage, flags, both item lists): the session sends its own, and refuses when Rynth's partner, stamp or items are not those of the trade the client shows, which changed since. The acceptance flags and the items' order are not compared: the deal is the same. |
| Salvage | Sends `0x027D` with an owned UST and owned, suitable items. An empty panel is optional. A panel open for that UST keeps its material rule and slot order. A direct request keeps Rynth's item order. Player-staged items block the request, and one unsuitable item refuses all of it. One behind an item action or the player's own salvage is held and sent once that settles; after 2.5 s it is busy, as is a second salvage or an item action behind a held one. It does not wait behind an earlier plugin salvage (below). Rynth receives an action acknowledgment and the usual server inventory and salvage messages. |

**Unanswered salvages (#9323).** Rynth counts a salvage as sent once it leaves, waits 3 s for its items to
leave the pack, and then uses the Ust and tries the panel; it does not read the acknowledgment. Stock ACE
sends nothing when it skips every item, and answers a bag combine only with the new bags: past 100 units
that is one capped bag (`salvage_handle_overages` off, the default), which the session cannot match to
the request. So a Rynth salvage goes out behind an unanswered one, as a Decal plugin's does. The player's
own salvage still waits (up to 60 s) for an answer to a plugin's item batch, since the result names no request;
a bag combine never gets a result, so it holds the player for at most 15 s.

**Held salvages (#9335).** A pickup keeps the item route for the walk and the animation: 0.8 to 2 s against
ACE, one after another while Rynth loots. A salvage answered Busy in that time cost a panel each time, since
Rynth does not read the answer. The hold ends before Rynth's 3 s do. Using a summoning essence does not hold
the route, and ACE salvages during the summon.

The log (`LogAcNativeSalvage`, Log level) names why a salvage was busy or refused, once per reason until one
goes out, and any salvage no server message matched within 15 s.

## Movement

The session offers `move` and `jump`. `FAcNativeRynthDrive` keeps Rynth's keys as Rynth's own
driver does: one forward or backward motion, one turn, one sidestep, its run flag and its own
autorun; a key's release lets go only of the motion it pressed, and `Ready` down ends forward and
the autorun. The movement adds them to the player's keys as it adds a Decal plugin's held motions
(`ApplyMovementInput`), so the player's own keys still join in. Only in the world, and not while
logging off.

- `STOP` is retail's StopCompletely, as the player's Stop key, after letting go of all of Rynth's keys:
  a key Rynth presses next moves at once. The player's Stop ends Rynth's autorun and its held keys (and a jump
  being charged) until Rynth presses that key again. Walk and run forward are one key, as in
  Rynth's driver: a plugin may stop with WalkForward what it started with RunForward.
- `FACE` turns toward the heading at the run rate (`TurnToHeading`, as Decal's FaceHeading).
- `JUMP` holds the motions its velocity names (forward or back, a sidestep; a forward speed of at most
  3.12, or 2.03 back, walks) and the jump key until the player's own charge reaches Rynth's extent,
  lets go, and drops those motions once the release is applied. The client's own speeds and height
  are the jump's; a press that charges nothing (the player cannot jump) lets go at once.
- Every key is let go when the connection drops or a new one starts, on a teleport, and when the
  player leaves the world. A server move-to ends Rynth's autorun as it ends the player's.

## Panels

The session offers `ui`: Rynth runs its own ImGui and sends what it draws; the client draws it and
sends the player's input back.

- **Transport thread.** `UI_TEXTURE` and `UI_FRAME` are decoded in `AcCore::RynthLink`
  (`DecodeUiTexture`, `DecodeUiFrame`); a malformed one (pixels not exactly its size, more than 4096
  draw lists, a command reading past its list's indices or vertices, bytes left over) is dropped whole. Textures are kept
  in order for the game thread; of the frames, only the newest. Everything is dropped when the
  connection becomes ready or closes: Rynth sends its font atlas again on its first visible frame
  of a connection, so textures outlive hiding the panels and a character switch,
  but never a reconnect or a new session.
- **Game thread.** `UAcRynthPanelsDomain` (after the link status domain) turns textures into
  transient `UTexture2D`s and paints each draw command as Slate custom vertices, clipped to its
  rectangle, in an overlay ordered with Mattekar's windows: resting at `AcUiZBands::RynthPanelsResting`
  (below Mattekar HUD and kit windows), raised to `AcUiZBands::RynthPanels` (above Mattekar HUD and kit
  windows, below notifications, Edit HUD, menus and shells) on a press over an exposed Rynth panel, and
  lowered again on a press over a Mattekar HUD panel or kit window. It sends `UI_VIEW` (the game
  viewport's pixels and DPI scale, visible or not) when it changes.
- **Scale (#9815, #10611).** Rynth's panels scale independently of Mattekar's UI Scale: `UAcRynthPanelsDomain`
  computes `View.Scale` from the viewport's DPI curve at UI Scale 100% multiplied by Settings > Interface >
  **Rynth Window Size** (50% to 300% in 5% steps, default 100%, shown while RynthCore plugins are enabled or
  connected). Rynth builds its font atlas at the scale it is sent and sends it as one RGBA
  `UI_TEXTURE`; one past the 16 MiB frame limit makes Rynth drop the client. With Rynth's own fonts the
  atlas is 6.6 MiB at scale 1, 13.3 at 1.5, 15.1 at 1.6 and 22.8 at 2 (4K); enlarged panel text adds to
  it. The link (`SendUiView`) clamps the connection scale to `[0.5, ConnectionUiScale]` (Rynth treats scales
  outside `[0.5, 4.0]` as 1, and anything above `ConnectionUiScale` overflows a frame), sends an area
  scaled by `1 / UiMagnification`, and converts both ways: vertices and clips come back in the player's
  pixels, the pointer and the camera's size go out in Rynth's (and `CAMERA` is resent when `UI_VIEW`
  changes so world-to-screen labels stay aligned). The rest of the client sees only the player's pixels.
  The limit starts at 1.5. Each atlas is measured and gives the next connection the scale that fills 90%
  of a frame; a connection that ends before its atlas came lowers it by a third. The scale first shown
  holds for the whole connection, since Rynth keeps its placed windows in pixels: changing Rynth Window
  Size or DPI applies at once through the magnification. The limit lasts for the process.
- **Input.** A Slate input preprocessor routes mouse events according to window order: while a higher
  Mattekar surface covers the pointer (Settings/System Menu, a kit menu, Edit HUD, a popup window, or a
  HUD/kit window above resting panels), Rynth receives a hover-leave move once and never takes the press
  or wheel. An uncovered press or wheel goes to Rynth, and not the game, while the last frame says a Rynth
  window is under the pointer and drew something there; its release goes to Rynth wherever the pointer is
  then. A window's contents are clipped to the window, so that clip counts whole; its frame and background
  are clipped to the whole area (ImGui does so), so their triangles count.
  Shell modals (`UMattekarSettingsSubsystem`) call `SetShellModalActive`, releasing held input and text
  focus until closed. Keys go to Rynth while it has the keyboard, and their releases follow. A press
  outside Rynth is the game's and ends Rynth's keyboard and text focus on our side at once: later frames
  that still ask for them do not count until one stops asking or the player presses in Rynth. Rynth hears a click
  on nothing and `FocusLost`, which end ImGui's text box and close its popups. While Rynth wants text, a zero-size widget holds
  keyboard focus so typed characters (surrogate pairs joined) reach it; when it stops, the keyboard goes
  back to what had it (a click into chat meanwhile keeps it there). Leaving the application lets go of
  everything (`FocusLost`); leaving the world does too, sent by the transport thread, since the
  connection outlives a character switch.
- **A stuck RynthHost (#9331).** Rynth sends no frame for input that changes nothing in its picture, so
  silence alone is not a fault. When input it took goes unanswered for 0.5 s, the session hides and shows
  the view, which a live Rynth answers with a frame at once (it sends its font again too). With no frame
  0.5 s later the game gets the mouse and keys, over Rynth's windows as well, until the next frame; the
  log (`LogAcRynthPanels`) says so.
- **Showing them.** On while the link is ready; `/rui` or `ac.Rynth.TogglePanels` hides and
  shows them, `ac.Rynth.Panels 0` keeps them off.
- **Checking them live.** `ac.Rynth.Pointer X Y` and `ac.Rynth.Click X Y` (development builds)
  move the pointer to, or left-click, pixel X Y of the area through Slate's own input path. Point
  first: Rynth learns a window is under the pointer one frame later.
- **Icons.** Plugin windows draw item, spell and UI pictures from the portal DAT named in HELLO. Each
  is one more texture (an id past the font atlas's), sent with `UI_TEXTURE` before the first frame
  that uses it and never deleted; a draw command names the texture it uses, so the panels draw any
  number of them.
- Not done yet: a live check of typing into a Rynth text box.

## Shapes in the world

The session offers `draw3d` (SPEC.md "Shapes in the world"): RynthAi's and RynthNav's route lines and
rings, and RynthVision's unclimbable slopes and water.

- `DRAW3D` is decoded in `AcCore::RynthLink::DecodeDraw3D` and replaces the last set; an empty one
  clears it. A kind this client does not know, or a shape cut short, ends the reading there; a shape
  with a value that is not a finite number is skipped, and past Rynth's limits (256 rings, 512 lines,
  8192 triangles) the extra ones are dropped. The newest set waits for the game thread; a new
  connection starts with none.
- `UAcRynthWorldDomain` (after the panels) draws it as Rynth's own renderer does, unlit and
  see-through, depth-tested against the world: a line is a flat strip `thickness` metres either side
  plus a 0.15 m wall, a ring a flat band plus a wall of its height (32 segments), a triangle itself.
  The points are in the player's landblock's frame (D3D axes: X east, Y up, Z north, metres from its
  south-west corner), placed through `AcUtil::AcWorldToUe`, and placed again when the world origin
  is rebased. `ac.Rynth.Shapes 0` hides them.
- `M_RynthShape` raises a shape by 1.5 pixels' width at its distance. Its pass draws without the
  temporal jitter that the scene depth has, and Rynth's own lift (0.15 to 0.2 m) is less than that
  error far away, so RynthVision's water and slopes flickered (issue 9461).
- `CAMERA` is the player's view: the landblock under the camera and UE's view-projection with that
  landblock's frame in front and depth turned to the spec's 0 at the near plane (UE draws reversed
  Z), and the view's size in pixels. Rynth puts its windows' labels over things with it
  (WorldToScreen).
- Tests: `rynth_link_test` (decoding and the camera's bytes), `Mattekar.NativeCore.RynthLink.Draw3D`
  (over the link) and `.WorldShapes` (the placement, and a point the camera puts where UE's does).
  `log LogAcRynthLink Verbose` logs each `DRAW3D` received, `log LogAcRynthWorld Verbose` each set drawn.
- The HELLO's `datDir` is the session's DAT folder, the one holding `client_portal.dat` and
  `client_cell_1.dat` (an extra-DAT server's own folder). rynth-host takes `--ac-folder`, then
  `datDir`, then the default install, and gives it to plugins (API v102 `GetClientDataFolder`):
  RynthVision's slopes and water and RynthAi's line of sight read the DATs there. An older
  rynth-host (plugin API before v102) looked beside `rynth-host.exe` instead.
  Server DAT patches stay in Mattekar's own overlay, which Rynth does not read.

## Developing without RynthHost

`py tools/rynthlink/stand_in_host.py` writes the discovery file and answers as a minimal Rynth
with the prefixes `/ra` and `/rynth`, and the plugin lists a RynthHost 0.5 answers (it runs no plugin
code; `/rynth` lists and switches them): `/ra status` reports what it has received (message kinds, pose, selection,
server time, own actions, cameras, coordinate clicks), `/ra select <hex id>` selects, `/ra draw` sends a ring at the player and a line north of it (`/ra draw off` clears them), `/ra panel [x y w h|off]` (or `--panel`) draws a clickable test panel and logs clicks, `/ra keys [off]` lets a click in it take the keyboard, `/ra stall <seconds>` stops answering with the connection open, `/ra say <text>`, `/ra use|drop|unview <hex id>`, `/ra apply <tool> <target>` (use with target), `/ra answer yes|no` (the server's last question), `/ra loot <item> <container>` and `/ra salvage <ust> <item>...` send tracked actions
(their results show in chat), as does `/ra raise vital|attribute|skill|train <id> <xp or credits>`, `/ra action` sends one Mattekar refuses, actions joined with ` ; ` go out back to back, `/ra bye`
drops the connection to exercise the retry. A `COORDINATE_CLICK` is logged and echoed to chat.
