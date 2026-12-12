# Native RynthLink client

RynthCore's plugins (RynthAi first) run in **RynthHost** (`rynth-host`), a separate program their
author ships. A game client connects to it over **RynthLink**, the author's local protocol:
[tombohar/RynthLink](https://github.com/tombohar/RynthLink) `SPEC.md` (protocol 1, draft 0.4, MIT).
The native session is such a client (ADR 0059 section 5; issue #7629). Mattekar ships nothing of Rynth's.

## Turning it on

Off by default. Launch with `-MattekarRynthLink` (or `ac.Native.RynthLink 1` in the console) to
turn the link on for native logins. The player starts RynthHost; with none running the session
carries on and tries again every 5 s.

The native lobby's Play page has a saved **Load RynthCore plugins** choice, hidden until a
RynthHost with RynthLink is released (`UAcLobbyDomain::IsLoadRynthCoreOffered`); while hidden, a
saved choice is not applied.

## Connection

- `FAcNativeRynthLink` (`AcClientNative`, transport thread only) reads
  `%LOCALAPPDATA%\RynthCore\link.json` (`{"port":N,"token":"..."}`) at each attempt and connects to
  `127.0.0.1:port` without blocking (a stale file costs at most a 2 s connect timeout, never a
  stall). It sends `HELLO`: protocol 1, the token, `client` `Mattekar`, the account name, the DAT
  folder and the capabilities `select`, `own_actions`, `action_results`, `replay`, `move`, `jump` and `ui`.
- `HELLO_ACK` makes it ready and carries the command prefixes and Rynth's `features`. A different
  protocol number closes the connection.
- A dropped connection, a malformed frame (length 0 or over 16 MiB), or more than 32 MiB queued
  for a Rynth that stopped reading closes it; the link tries again 5 s later. Unknown frame types
  are ignored.
- The framing and binary bodies are `AcCore::RynthLink` (`AcClientCore`, tested by
  `rynth_link_test`); the connection by `Mattekar.NativeCore.RynthLink.*` against a fake Rynth.

## What the session sends

| Frame | When |
|---|---|
| `SERVER_MESSAGE` | Every inbound game message, opcode first, before the session handles it (beside the Decal ring's record). |
| `OWN_ACTION` | Every game action (`0xF7B1`) the session sends, as action type and payload, except a use or cast sent inside one of Rynth's actions (Rynth counts its own busy). |
| `POSE` | The player's position and ground flag: every 0.1 s while it changes, every 1 s while it does not. In the world only. |
| `SERVER_TIME` | Local time plus the transport's server clock offset, once a second. |
| `SELECTION` | The selected object when it changes, and at each new connection. In the world only. |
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
- Pose, server time, selection and own actions are not held for the replay: Rynth keeps a pose that
  comes before the player's object.

## What Rynth asks for

| Frame | Native behavior |
|---|---|
| `PRINT` | Each line is shown in chat with Rynth's chat type. |
| `SELECT` | Selects the object, as a click does (an unknown object clears the selection). |
| `SEND_ACTION`, `SEND_ACTION_TRACKED` | Run through the session's typed operations (below). A tracked one is answered with `ACTION_RESULT`: accepted, busy or refused, code 0. |
| `KEY`, `AUTORUN`, `STOP`, `FACE`, `JUMP` | Rynth's held keys, beside the player's (below). |
| `UI_TEXTURE`, `UI_FRAME` | Rynth's panels, drawn over the HUD (below). |

## Actions

Each of the 22 types in SPEC.md "Action types" is decoded and checked in `AcCore::RynthLink::DecodeAction`
(exact payload size, values in range); any other type or a bad payload is refused, never sent raw.
Only in the world, and not while logging off. Each maps onto what the player's own input does, and
runs at once on the transport thread: its game action, if any, is sent inside the call, so accepted
means sent to the server, as the spec says. Chat is the exception: it joins the gameplay queue in
order behind the player's lines and is answered when queued (it is sent unless the session closes).
The combat bar holds an attack or a stance change until the character is ready for it: a tracked
one is answered when it is sent, or refused when the bar drops it unsent (it allows 8 s for a stance
and 15 s for an attack). A Talk starting with `@` is an ACE admin command, which the server runs from Talk, as it does the
player's typed one.

| Actions | Native operation |
|---|---|
| Use, use with target, put in container, split to container, get and wield, merge, give, stop viewing contents | The inventory route: held as `RequestInventory` holds the player's (one item action at a time, so one behind another is busy), then planned and sent by `SendInventory`. A use or move the plan refuses is refused; one that is not ready (attacking, the use pacing) is busy. A craft that would ask the player locally is refused, as a Decal plugin's is. |
| Cast, targeted or not | `SendSpellCast`: the spell table checks, then the cast. |
| Melee and missile attack | The combat bar: Rynth's power, then a press and release at its height, and the bar's step at once. Refused outside the matching stance and with the advanced combat interface on. The target becomes the selection (the ordinary interface attacks what is selected). |
| Cancel attack, change combat mode | The combat bar's cancel (refused when there is nothing to cancel); the stance request (busy while a change is pending, refused when already in it). |
| Talk, tell, emote, soul emote | A chat command straight into the gameplay queue (Latin-1 text): not parsed as a typed line, nor offered to Rynth or Decal. |
| Identify | An appraisal (`SendAppraise`). |
| Query health | Accepted for the selection, which the session already queries; refused for anything else, which would take the server's one health target from it. |
| Answer a confirmation | The same answer path as a Decal plugin's (social, crafting, then the server's question). |
| Salvage | Sends `0x027D` with an owned UST and owned, suitable items. An empty panel is optional. A panel open for that UST keeps its material rule and slot order. A direct request keeps Rynth's item order. Player-staged items block the request. Rynth receives an action acknowledgment and the usual server inventory and salvage messages. |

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
  rectangle, in an overlay at Z band `AcUiZBands::RynthPanels` (470). It sends `UI_VIEW` (the
  game viewport's pixels and DPI scale, visible or not) when it changes.
- **Input.** A Slate input preprocessor sends the pointer's position always (and never takes it
  from the game). A press or wheel inside the area goes to Rynth, and not the game, only while the
  last frame says a Rynth window is under the pointer; its release goes to Rynth wherever the
  pointer is then. Keys go to Rynth while it has the keyboard, and their releases follow. While
  Rynth wants text, a zero-size widget holds keyboard focus so typed characters (surrogate pairs
  joined) reach it; when it stops, the keyboard goes back to what had it (a click into chat meanwhile
  keeps it there). Leaving the application lets go of everything (`FocusLost`); leaving the world
  does too, sent by the transport thread, since the connection outlives a character switch.
- **Showing them.** On while the link is ready; `/rui` or `ac.Rynth.TogglePanels` hides and
  shows them, `ac.Rynth.Panels 0` keeps them off.
- **Checking them live.** `ac.Rynth.Pointer X Y` and `ac.Rynth.Click X Y` (development builds)
  move the pointer to, or left-click, pixel X Y of the area through Slate's own input path. Point
  first: Rynth learns a window is under the pointer one frame later.
- Not done yet: Rynth's own icons (the spec does not send them), and a live check of typing
  into a Rynth text box.

## Developing without RynthHost

`py tools/rynthlink/stand_in_host.py` writes the discovery file and answers as a minimal Rynth
with the prefix `/ra`: `/ra status` reports what it has received (message kinds, pose, selection,
server time, own actions), `/ra select <hex id>` selects, `/ra say <text>` and `/ra use <hex id>` send tracked actions
(their results show in chat), `/ra action` sends one Mattekar refuses, `/ra bye`
drops the connection to exercise the retry.
