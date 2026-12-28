# Native Decal action requests

The native session can expose a local action endpoint and its read-only game
message ring to one x86 Decal sidecar. A native login opens it wherever Decal
and the plugin host are installed, so the ring holds the login records a sidecar
replays even when Load Decal is ticked only at character select (#5934). At the
character list, as retail Decal loads plugins before login, and again at each
world entry, the lobby reads the saved Load Decal choice and, when ticked, starts
the sidecar the install carries (`game\DecalHost\MattekarPlugins.exe`;
`out\decal_plugin_host` in a checkout) with `--native-actions <endpoint>`,
logging its output under `LogAcDecalHost`. It tries once per stay at the list
and once per entry, and keeps one sidecar per login (#5956). A return to character
selection keeps its endpoint and message ring. The refreshed `0xF658` resets
the plugin character and world filters, and the next `0xF657` starts the new
character. The returned roster accepts pre-world character selection again.
Plugins see typed lines, incoming server text, chat link
clicks and server prompts first only while that sidecar runs: with none running
the session neither offers a line nor defers a prompt, so nothing waits for a
host that is not there. The session closes the endpoint when it ends, and the
sidecar exits by itself. For a sidecar you attach by hand, launch the editor with
`-MattekarNativeDecal` and select the native backend: the lobby then starts none
and treats the endpoint as hosted for the whole session.

The Load Decal choice is the global `load_decal` boolean in
`LOCALAPPDATA/Mattekar/Login/lobby.json`, defaulting to false. The roster and
lobby edit the same value; creating an account does not reset it. Changing it
at the roster takes effect before the coming entry. Unticking requests normal
plugin shutdown, immediately removes the overlay/marker source and stops chat
interception. Ticking again starts a fresh host once the previous host exits;
the existing login ring remains available for its replay. Each choice change
resets the once-per-list/entry start guards. The final choice is also applied
at entry, independently of which host started earlier at the roster.

The lobby owns a manual-reset stop event named
`Local\Mattekar.Decal.Stop.v1.<endpoint>` for each automatic host. The host
opens it read-only and checks it before dispatching the next ring record. A
signal leaves its ordinary pump through the same cleanup path as endpoint
closure, unloading plugins, filters and services. It does not close the game
session or discard the replay log. The existing bounded shutdown grace applies
to a host whose plugin prevents cleanup. Manual developer hosts keep their
existing lifetime; no stop event is required for them. This new lifecycle event
does not change the action request or message-ring layouts.

After the character enters the world, the log prints
`Native Decal endpoint <pid>.<session-id>`. Pass that value to the
installed-plugin host.

```powershell
& .\out\decal_plugin_host\MattekarPlugins.exe --native-actions $endpoint 60
```

Without further arguments the sidecar loads the player's enabled Decal
services, network filters and plugins into one process. Listing registered
class IDs after the duration loads exactly those instead, enabled or not. The
sidecar matches the ring to the process ID and creation time. Its endpoint name is
unique to one login. Each action names the character reported by the plugin's
live Character Stats filter. The native worker checks that character before
dispatch and closes the endpoint when the session closes.

| Hook or callback | Native behavior |
|---|---|
| `SelectItem`, including ID zero | Select a resolved object in the active world or clear the selection. |
| `get_CurrentSelection` | Read the native session's published selection, including changes from the native UI. A successful plug-in `SelectItem` is visible to the caller immediately. |
| `get_ChatState` | Read whether the in-world chat entry owns keyboard focus. A focused entry reports `VARIANT_TRUE` whether empty or holding an unsent draft. |
| `CastSpell` | Use the spell already known to the character and the explicit target or current native selection. The native cast route checks the spell and components and answers once the cast is sent, as retail Decal returns after handing the cast to the client; the server's UseDone reaches the plugin as the game's own events. The sidecar's plugin thread waits on this reply, so holding it to UseDone froze the player's chat and plugin windows through a buff sequence (MATTEKAR-15). A cast the session declines itself (Refused) or that waits behind another use (Busy) returns `S_OK` to the plugin (#5654); the session's notice still tells the player why, once per run of the same refusal (#9333). |
| `UseItem`, mode 0, and `ApplyItem` | Use the native inventory route and its one pending item action. A server-backed use waits for the matching server result. A use the session drops (Busy while one is pending, or Refused, as inside the 0.2 s use throttle) returns `S_OK` to the plugin, as retail Decal returns after handing the use to the client; a server refusal reported on the pipe is not raised as an exception either. The screen notice shows a refusal once per run of the same action, item, target and reason, and never a busy one: the player did not act (#9333). Using an owned Ust opens the existing local salvage panel. An `ApplyItem` (or `UseItem(item, 1)`, which the sidecar sends as `ApplyItem` on the current selection) of an uncharged mana stone on an item, or of salvage with the crafting chance dialog off, sends at once without the warning the player's own cursor pick asks first (`ItemHolder::TargetAcquired`). Retail's use on the selected target (`ItemHolder::UseObject`, `0x5898B0`, use state 1) checks only that the pair is compatible, and VTank's mana tank (`ApplyItem(empty stone, loot item)`) drains loot into its stones unattended on stock (#8420). With the chance dialog on, the server's chance question follows, which a plugin can answer. A chess board stays a gameplay UI action. |
| `SalvagePanelAdd` and `SalvagePanelSalvage` | Send fixed-size v13 action requests of kinds 20 and 21. `First` carries the owned item on add and is zero on submit. All other argument words are zero. The session uses the player's current [Salvage panel](crafting.md#decal-sdk-hooks), acknowledging both calls even when the panel has no work. |
| `RequestID`, including the Adapter identify queue, and UtilityBelt appraisal | Submit an action request of kind 9 (added in v3) with the nonzero object id in `First` and the other arguments zero. The native session sends [IdentifyObject](routine-callbacks.md#0x00c8-identifyobject) without changing selection or starting an examine-panel operation. |
| UtilityBelt confirmation reply | Send yes or no against the active native Fellowship, allegiance or crafting-chance type, context and inbound ring record. The reply updates the same pending state the native UI uses. |
| UtilityBelt confirmation fallback | Present the same native prompt immediately when the helper leaves the answer to the player. The native session validates the same type, context and record. If the sidecar is absent or slow, it presents the question after a 750 ms grace period. |
| Typed chat (`ChatCommandResult`) | Both chat views submit through the session's chat path. With the endpoint enabled the session first offers each line to the plugins (Decal's chat parser event). A line a plugin eats, such as `/vt start`, never reaches the server. An uneaten line, or one the sidecar has neither answered nor acknowledged within 300 ms, takes the normal path. The sidecar acknowledges a line (`ChatCommandResult` with `Second` = 2, v7) before its plugins run, and the session then holds it for their answer up to the action timeout (17 s): a plugin that acts on the line and waits for the server, as a VTank `mexec` cast does, no longer lets an eaten line reach the server (#5647). |
| `InvokeChatParser` (UtilityBelt's `/myquests`) | The plugins see the line first through the chat parser event. One no plugin ate goes to the session on the sidecar's next frame as a v4 action request of kind 10 (`RunCommand`), the line following the request as UTF-16LE, at most 256 characters. The session handles it as a typed line and does not offer it to the plugins again. |
| `Decal.dll` `DispatchOnChatCommand` (UtilityBelt's think output) | The sidecar's `compat\Decal.dll` forwards the [cdecl chat command export](decal-chat-command-export.md). The export offers the line through the chat parser event and returns 1 when a plugin eats it. The caller may send an uneaten line through `InvokeChatParser`. |
| `SetAutorun` | Send a fixed-size v5 action request of kind 11, with `First` set to 1 for start or 0 for stop and other arguments zero. The reply acknowledges the request before the next physics frame applies it. |
| `SetCombatMode` | Send a fixed-size v6 action request of kind 12, with `First` set to the stance (1 peace, 2 melee, 4 missile, 8 magic, the game's own combat-mode numbers) and other arguments zero. The session makes the stance toggle's request: the server's ChangeCombatMode, sent once motion allows and confirmed by the player's combat-mode quality. The current or already-requested stance succeeds without a change. The reply is Busy while another stance change waits, and Refused in portal space or when the held items cannot enter the stance. The sidecar returns success to the plugin for both, as retail Decal hands the stance to the client and returns. |
| `Logout` | Send a fixed-size v8 action request of kind 14 with all arguments zero. The session queues its ordinary character-logoff request and acknowledges it before waiting for the server. A duplicate pending request returns Busy, which the sidecar treats as retail request success. The returned roster keeps the session and endpoint alive. |
| Private `AbortAutomaticAttack` callback | Send a fixed-size v11 action request of kind 18 with all arguments zero. The session applies ordinary combat Cancel input; idle sends nothing and active attack state follows the existing server cancellation route. The callback has an opaque owned receiver and returns void. See [the observed lookup ABI](decal-combat-api-differential.md). |
| `MoveItem` overloads | Send v9 MoveItem (15) or MergeStack (16), with the hook's selected quantity in the appended Quantity field. The native session uses its ordinary inventory operation owner for whole moves, splits and merges. See [the observed overloads and callback projection](decal-inventory-events.md). |
| `GiveItem` | Send v12 GiveItem (19), with source/recipient in First/Second and the source quantity in Quantity. The ordinary inventory planner and server own the transfer. See [the selected and unselected public controls](decal-give-item.md). |
| `FaceHeading` | Send v14 `FaceHeading` (22), with the compass heading's float bits in `First` and the normalized SDK flag in `Second`. The session acknowledges an accepted local turn and publishes ordinary position updates. See [the stock compass and reporting observations](decal-face-heading.md). |
| `TradeAdd` | Send v17 `TradeAdd` (29), with the whole item IID in `First` and other words zero. The transport sends the ordinary AddToTrade at slot zero, independent of the selected amount. See [the typed stock contract](decal-trade-add.md). |
| Trade accept/decline/reset/end | Send v19 kinds 33-36 with all arguments zero. Accept serializes the server-confirmed trade snapshot, including empty or initially closed states; the other operations use their ordinary payload-free requests. See [the measured trade-group contract](decal-trade-group.md). |
| Fellowship recruit/open/quit/disband | Send v21 kinds 38-41 through the ordinary social encoder and return normally. Recruit requires a known explicit object IID; SetOpen uses the exact VARIANT_TRUE test. Only inbound events change membership. See [the retail SDK dispatch and failure](decal-fellowship-hooks.md). |
| Private `AutoWield` callback | Send v23 `AutoWield` (44), with the item in `First` and the slot side (0, or 1 for the off hand) in `Second`, other words zero. The ordinary inventory planner owns the wield, including a swap's displacement; the callback answers true once the first inventory action is sent, as stock does. See [the stock cases and native route](decal-vtank-auto-wield.md). |
| Private fellowship create (string ctor and `Event_Create`) | Send v24 `FellowshipCreate` (45), with the share flag in `First` and the name following the request as UTF-16LE. The session sends the ordinary CreateFellowship with the name as given. The sidecar's strings are host-owned buffers VTank releases through their own vtable. See [the declared calls and native route](decal-vtank-fellowship-create.md). |
| UtilityBelt `setmotion` / `clearmotions` (`ACCmdInterp::SetMotion`) | Send v25 `SetMotion` (46), with the held set in `First` (`AcInputButtons` directions, plus run unless the plugin asked to walk; zero releases) and other words zero. The session holds the directions as keys alongside the player's own and releases them when the sidecar process ends. See [the movement tool's client calls](decal-physics-projection.md#player-motion-state). |
| UtilityBelt jump | Send v27 `Jump` (47) with the f32 heading, extent, forward rate and sidestep rate in `First`, `Second`, `Third` and `Quantity`. The session launches through its ordinary jump physics and sends the autonomous Jump action. The v11 pose snapshot supplies the current run rate and ground contact for the helper's launch and landing callbacks. See [the helper's jump calls](../offsets/utilitybelt-compatibility.md#jump). |
| UtilityBelt options, allegiance, fellowship leader, dismiss and tells | Send v28 kinds 48-54. `GetPlayerOption` carries the option in `First` and its value comes back in the reply's `Detail`; `SetPlayerOption` adds the new value in `Second`, and the session saves it at once. `SwearAllegiance`, `BreakAllegiance`, `FellowshipDismiss` and `FellowshipAssignLeader` carry the target in `First` and go through the ordinary social encoder. `TalkDirect` carries its target in `First` and its line as UTF-16LE after the request. See [the client calls](../offsets/utilitybelt-compatibility.md#options-allegiance-fellowship-and-tells). |
| Vendor sell list | Send v15 `VendorSellListAdd` (23), `VendorSellListClear` (24) or `VendorSellAll` (25). The native worker stages unique whole items, splitting a selected partial quantity through ordinary inventory first. Submit uses normal vendor validation and sends empty lists too. See [the measured public sell contract](decal-vendor-sell.md). |
| Vendor buy list | Send v16 `VendorBuyListAdd` (26), `VendorBuyListClear` (27) or `VendorBuyAll` (28). Add carries the stock object IID in `First` and the signed amount in `Second`. Submit uses normal buy validation and sends empty lists too. See [the measured public buy contract](decal-vendor-buy-list.md). |
| Character select clicks (`EnterCharacter`) | Before login a filter may pick a character by posting clicks to Decal's window, as ThwargFilter does for a launcher (see below). The sidecar sends a fixed-size v7 action request of kind 13 with `PlayerId` 0, the character ID in `First` and the other arguments zero. The session answers it only at the character list, and only for a listed character that is neither deleted nor greyed out (Refused otherwise). It enters through the roster's own Enter path (`RequestEnter`): Busy while another entry or character change is pending. Any other request before a character is in the world, and this one while entering or in world, is StaleSession. Every request before login is answered at once, also while a character change is pending, never left to the 17 s action timeout. |
| Server chat to the plugins | A private v10 offer raises the chat text event before publication and returns `Eat` through `ServerChatResult` (17). Text has its printed newline and speech prefix. A missed or stalled answer releases the line; a late callback still delivers information to plugins. See [server chat interception](decal-server-chat.md). |

CastAway repeats `UseItem(wand, 0)` while preparing a self-buff. On stock,
the Training Wand equips from the pack and stays equipped on the repeat.
The native inventory UI's use of a wielded item can stow it, so the plugin's
use of a wielded caster instead follows its useability. A caster with no
use action, such as the Training Wand, completes locally. This leaves the
wand in hand for `SetCombatMode(8)` and `CastSpell` (#7537).

On visible stock, the public `IACHooks::get_ChatState` call returned `S_OK`
with raw `VARIANT_FALSE` (0) while idle and `VARIANT_TRUE` (-1) after the
chat entry took keyboard focus. The result stayed true after one character
was typed into the entry without submitting the draft. Native publishes the
focus of its active chat surface in the version 5 Decal overlay's UI snapshot.
The sidecar reads that snapshot when the hook is called. The state clears when
focus leaves the entry or the character leaves the world.

The sidecar sends typed requests over the local named pipe. The transport
thread uses the same encoders and action sequence as native gameplay. The
sidecar waits for the backend's result and checks request and player identity
before returning it to the plugin. A late item result is tied to its original
pipe request. A replaced or canceled confirmation invalidates the old reply
even if the server reuses its context ID.

Login callbacks can make the same synchronous hook requests as a render-frame
callback. An untargeted use of the resolved local player with useability 1 is
the [local self-use](native-inventory-actions.md#direct-use-of-the-local-player)
path: it needs no outgoing Use and no server UseDone. A transport failure must
remain distinct from that local success or a gameplay refusal. Pipe-open
diagnostics identify the action, item, elapsed time and Win32 error.

On rendered stock, a plugin's `Logout` returned normally and the character
filter raised `Logoff(Requested)` followed by `Logoff(Authorized)` before plugin
shutdown at the returned roster. The native host raises Requested once when it
observes the outgoing character-logoff record. It raises Authorized once
before dispatching the inbound `F653` acknowledgment. The character-list
packet clears the character and supplies authorization if the acknowledgment
was absent. An ordinary subsequent entry starts fresh plugins and resets the
lifecycle guard. While a logoff is pending, the worker
continues serving the action endpoint so a synchronous plugin command can finish
its chat-interception answer. Gameplay hook requests during that interval are
stale; a duplicate Logout, local plugin text and the pending chat answer remain
answerable.

Opening a busy pipe and awaiting its reply share the existing 17-second action
deadline. During world entry the session can take more than 250 ms to release
the preceding connection. The host waits for that connection to become
available, then sends the new request once. It never resends an action after
writing it, and a missing or closed endpoint remains a transport failure.

An appraisal pipe reply reports transport acceptance. The sidecar receives
the later appraisal profile through the message ring and Decal's existing
filters. Its object id identifies the response even when the server refuses
the appraisal. The native endpoint forwards explicit requests without polling
or retries. ACE's last-appraised target follows the ordinary server rule.

Retail VTank starts autorun while following a waypoint and clears it on
macro stop. Native autorun adds forward movement when the player's input
has no forward or backward command. Explicit longitudinal input takes
precedence. The player input continues to supply turning, camera heading
and gait. With no enabled manual input, autorun uses forward run in the
current actor heading. The native movement interpreter emits the ordinary
movement actions and collision remains in the player simulation.

The process making the first start owns autorun for that native session.
Repeated requests from that process are idempotent. The endpoint identifies
the process from the pipe connection and retains a handle while autorun is
active. Process exit releases movement as an explicit stop would. Closing
the native session releases the handle.

With the native Decal endpoint disabled, the native UI presents questions on
receipt. Client-local confirmation prompts always go straight to the native
UI. The native session owns the pending question and closes it on cancellation
or logoff.

ACE's UseDone carries a status code without the spell or item identifier.
With the Decal endpoint enabled, spells and item use share one pending slot.
If a UseDone times out, another use or cast waits for the outstanding reply
to arrive or for the session to end.

The retail backend continues to use in-process Decal for retail-owned pending
and busy state. The retail sidecar observer supplies read-only gameplay hooks.
Native attacks, other movement controls, specialized UseItem modes,
salvaging, and unrouted inventory operations remain gaps. The sidecar's idle
and presentation settings are local.

The native ring carries complete application messages after reassembly and
accepted outbound application messages. A same-vendor VendorInfo refresh
delivers the helper's updating-close callback before the next open. A close
accepted by the native vendor session publishes a private direction-3 record
with queue zero and two 32-bit fields, notice type 1 and vendor ID. The sidecar
handles it locally and skips Decal network dispatch. A typed line goes out as
notice type 2 with the offer's sequence in place of the vendor ID, followed by
the line as UTF-16LE (at most 256 characters); the sidecar raises the chat
parser event and answers with `ChatCommandResult` (sequence, 1 if eaten). A
sidecar that attaches mid-session replays the ring to rebuild its state, but it
does not offer lines committed before it attached: the session has already
answered or released them. A click on a `<Tell:IIDString:id:text>` link in a chat line goes out
as notice type 3 with the link's id in place of the vendor ID, followed by its text as UTF-16LE
(at most 256 characters); the sidecar raises the chat click event (`ChatClickIntercept`, the
text and id), as the retail client's `TextTag_IIDString` click notice reaches Decal. Like a
typed line, a click committed before the sidecar attached is not raised.

In the htpc play-loop comparison (#6846), the stock chat log rendered
the plugin's Corpse and Rare labels with either closing form. Both close
tags have a `<`, then one or two backslashes (each `0x5C`), then `Tell>`.
The first matching close ends the label. The tag's ID and payload are
carried unchanged into the same chat click event. The payload can contain
a signed-looking item ID as text. The ID at the start of the tag remains
unsigned.

The htpc stock comparison (#6851) showed one clickable coordinate in a
loot notice. Clicking it changed the GoArrow destination to the displayed
coordinate. A native Decal text trace of the equivalent Trophy notice
showed how it was wrapped. In the outer `IIDString` tag, both the payload
and the label were the same complete inner `IIDString` link. Both tags used
ID `110011`. The inner payload and label were the bare coordinate.
Render the inner label once and deliver its ID and bare payload on click.
Recognize the wrapper only when both complete inner tags are identical and
use the outer tag's ID. Other nested text keeps the existing recovery path.

The mapping's name also ends in `ActionVersion` (`Mattekar.Decal.Messages.v12.28`), so a host built for
another version finds no ring and stops, instead of loading plugins whose actions reach no pipe (#10095).
The native mapping holds a 64 MiB ring (`NativeMessageDataBytes`;
the retail bridge's is 4 MiB), so a sidecar started mid-session still finds the login records to
replay. Measured native rates are about 50 B/s idle in town, about 0.55 KB/s in steady combat and
about 30 KB per landblock load, so a normal session does not wrap it. A sidecar that attaches
after the ring has wrapped rebuilds its state from the replay log below instead (#5578). The mapping adds one aligned 32-bit selection field
immediately after the ring data. The transport publishes the current object ID before queued
chat offers and before acknowledging a successful plug-in selection. Zero means clear,
including when the selected object leaves the world. The sidecar reads the field on attachment,
even after the ring wraps, and refreshes its projection as it pumps the ring. Changes between
transport passes can coalesce. Version 8 appends the synchronized [game clock](game-time.md#decal-clock)
after the replay log. Version 9 appends the [busy state](decal-busy-state.md) after the clock.
Version 10 appends a seqlocked local player pose containing the player ID, cell, origin and
quaternion. Version 11 adds ground contact and run rate to the pose. The transport writes the
snapshot from each completed simulation frame and clears it on character reset. After draining
its attach backlog and replay, the sidecar takes the snapshot before frame callbacks and applies
it to the matching local player. Each version changes only the message mapping.
Retail's ring and its format are unchanged. Transport authentication datagrams stay within the
native connection. Keep raw action captures local.

### Late attach: the replay log (#5578)

The native transport keeps a compacted replay log beside the ring: the records that define the
session's current state, in their original order, with their original direction, queue and
sequence. It sees every record it writes to the ring, at the same point. The rules mirror what the
sidecar keeps (`CoreHost::Observe`, its WorldFilter and the CharacterFilter's shadow), applied as
each record arrives:

- **CharacterList** (inbound) starts the log over with the latest WorldInfo (the sidecar keeps the
  world across it), then itself. **WorldInfo** keeps only the latest.
- **EnterWorld** (outbound) drops everything except the CharacterList and WorldInfo, then keeps
  itself. **LoginComplete** is kept. **CharacterLogoff** keeps only the latest.
- The object rules follow the sidecar's world, which tracks each object's instance:
  - **CreateObject** at the object's current instance refreshes it. It drops the object's earlier
    description, position and other physics updates, and stack size. It keeps the
    object's placement, quality deltas and appraisal, and moves the appraisal after itself,
    because an appraisal needs the object.
  - **CreateObject** at another instance removes the object. It drops all of the object's
    records. A new object's create drops nothing.
  - **DeleteObject** at the current instance, or for an object the log has no create for, drops
    the object's records and itself. A delete for another instance is dropped and changes
    nothing, as the sidecar ignores it. So is a **position update** for another instance.
  - The bare **InventoryRemoveObject** (`0x0024`, no GameEvent envelope) removes the object
    whatever its instance, so it is handled as a delete at the current instance. The session
    also writes one when it forgets an object itself, 31 s out of sight (#8615): the server
    forgot it too and sends no delete when it later decays, and the sidecar's world, which
    follows only server messages, would otherwise keep it. RynthLink gets the same message.
  - Removing an item does not undo a placement that a kept contents list or PlayerDescription
    made, so in that case the record that removed it stays: the delete, or the previous create.
    Only the latest such record per item is kept.
- **Object updates** (position, motion, vector, state, parent, pickup, description, a public
  quality delta) keep only the latest of their kind for that object. An
  **appraisal** keeps only the latest that the sidecar
  applies: a successful one, of an object it holds, in a GameEvent for its character (as
  EnterWorld or PlayerDescription named it); it drops any other.
- **PlayerDescription** keeps only the latest and drops the private quality updates before it,
  as it resets the shadow's quality timestamps. A **private quality update** or public quality
  delta keeps only the latest per message and quality, but one whose timestamp the shadow would
  reject as older (`IsCurrentQualityStamp`) leaves the held one and is dropped.
- **Inventory events** keep only the latest placement (container, wield, remove, drop) and the
  latest stack size per item, the latest contents per container (which stays when the container
  is removed, as its items keep their placement), the latest close-container event and the latest
  vendor. The sidecar's placements add up: a later list or PlayerDescription that leaves out an
  item does not unplace it. So a superseded list or PlayerDescription stays while it is still the
  latest record that placed some item, and goes once each of its items is placed again or removed.
- **Vendor**: a VendorInfo with a vendor (the native sidecar ignores zero, and another
  character's) is kept as the latest vendor. A **vendor-close notice** (a local notice) for the
  vendor the sidecar has open supersedes it; any other notice is dropped (chat offers are never
  state).
- **Enchantments** follow the sidecar's registry. Each active one keeps only its latest update, in the
  place of the update it replaced (a recast, or another timed layer of the same spell), because the
  registry keeps its list order. A removal, dispel or purge drops the updates it ends and is not
  kept, except where it ends an enchantment that a list named (the PlayerDescription, or one update
  message for several): then it stays, with that enchantment's update. Two updates of one enchantment
  also both stay where a replay would treat the later one differently in the earlier one's place (it
  became endless, say, or two layers of the spell were active at once). **Spellbook** changes keep the
  latest per spell. A PlayerDescription lists the spells and enchantments itself, so it drops all of
  these before it.
- **Fellowship**: the latest full update, and the latest update per fellow after it.
- **History, not state, is dropped** (#9332): chat (communication events), combat notifications,
  attack start and done, health replies, sounds, play scripts, UseDone, inventory failures and
  salvage results. A day of fighting filled the log with these and it lost the session.
- **Outbound game actions**: only the latest, and the latest combat mode change, are kept (the
  sidecar tracks the last action sequence and the combat mode).
- **Anything else**, inbound or outbound, including a message the core cannot decode, is kept
  (plugins see it through the network filters), but only the latest 1 MiB of it together, so it
  cannot push out the state.
- The log is bounded by the tail's 16 MiB, counted as framed records. Past it the log drops
  everything but the latest WorldInfo and overflows until the next CharacterList, so its memory
  stays bounded and a request gets the overflow status. The session logs a Warning when it happens.

A sidecar reading a wrapped ring asks for the log through the mapping's tail, after the selection
field. The tail is 8-byte aligned and holds a request ID the sidecar writes, then the response:
a sequence word (odd while the transport writes it), the request ID it answers, the ring epoch and
commit cursor the log covers, a status (1 complete, 2 overflow), a record count, a byte count and
the records, framed and padded as ring records. The transport answers on its worker thread
between messages, so the log and the cursor describe the same point of the stream. The sidecar
copies the response under the sequence word, checks that the epoch is the ring's and that the
cursor has not been lapped (else it asks again). It delivers the records through the same path as
ring records, where an unwrapped ring's backlog goes: after the plug-ins start, so they see the
session's login as events. It then reads the ring from where it attached. The records up to the
log's cursor are already in the log, so it delivers only the chat offers among them, which were
typed after it attached and which the log never holds. If that attach point was lapped in the
meantime, it resumes at the log's cursor. An overflow, or a log it cannot obtain, gives the
one-time relog notice instead. The replay-log record layout is unchanged in version 10.

`MattekarPlugins --replay-equivalence <endpoint> <dump-prefix>` checks the rules against a live
session whose ring has not wrapped: one host reads the ring from its start to the log's cursor,
another replays the log. Their state must match, and both dumps are written. The dump covers:

- the CharacterFilter: identity, server, account, roster, options, qualities, attributes,
  vitals, skills, spells and effects;
- the WorldFilter: each object's identity, place, stack, origin and appraisal, and pending
  placements;
- the Hooks and UtilityBelt state. The synthetic surface fixture does the same across a wrapped ring.
Measured on a native session (logins, teleports through six towns, buffs, experience, item
creation, 16 kills and corpse decay): the log held 285-445 records and 71-87 KB while the ring
grew to 364 KB, and the state matched at every check.

### Character select clicks (#5956)

ThwargLauncher picks the character for a launch through its Decal filter,
ThwargFilter. Its behaviour, read from the public ThwargLauncher source (none of it
copied), is as follows.
- The launcher writes a launch file before it starts the game exe:
  `%APPDATA%\ThwargLauncher\LaunchFiles\launch_ThwargFilter_<server>_<account>.txt`,
  with the server name, account and character.
- On the character list (`0xF658`, which carries the account), the server name
  (`0xF7E1`) and DDD_EndDDD (`0xF7EA`), the filter starts a one-second timer.
- Its first two ticks click (350, 100) to skip the intro movies.
- Its third tick reads the launch file. The filter refuses a file older than
  45 seconds, or one for another server or account. It finds the named character
  in its own copy of the list, sorted by name, ordinal. It then posts
  `WM_MOUSEMOVE`, `WM_LBUTTONDOWN` and `WM_LBUTTONUP` to Decal's window twice: on
  the character's row, then on Enter.

Retail pins character select to 800x600. Its list splits the band y 209 to 532
evenly over the account's slot count (the character list's allowed-characters
word), one row per slot in name order. The filter clicks a row at
x 121, y 209 + h / 2 + h * index, where h = 323 / slots, and Enter at (348, 389).

The sidecar now starts at the character list, so the filter sees those messages,
replayed from the ring. Before a character is logged in, the sidecar reads each
button release on its Decal window, after the plugins' own handling
(`AcCore::FCharacterSelectClicks`):
- A release on a row band (x 21 to 220) selects that row's character, and an empty
  slot clears the selection.
- A release on Enter (x 318 to 377, y 377 to 400) sends `EnterCharacter` for the
  selection, once.
- Every other click does nothing here.

UE never forwards its own input to the sidecar before login: the overlay and its
input open only in world.

The filter's launcher handshake needs nothing from the session:
- Its launch response (`launchResponse_ThwargFilter_<server>_<account>.txt`) and
  its `Running\game_<pid>.txt` heartbeats are keyed by server and account.
- Both name the filter's own process, which is the sidecar's managed process, not
  the host or the game. ThwargLauncher therefore tracks that process.
- In ThwargLauncher's advanced mode, a kill or relaunch on a missed heartbeat ends
  only the plugins; the game and its session go on. The response also gives
  advanced mode the login confirmation that ADR 0006's opt-in heartbeat emitter
  stands in for on retail.

The filter's 45-second window runs from the launcher's start of the game exe to
the character list. A packaged game's time is unmeasured; the #5875 packaged
check was already taking console commands 12 s after start. A development
`-game` start from editor binaries took 52 to 68 s, so the filter refused its
launch file. Checked live with an exact
emulation of the launcher's side, Decal injected into the host as `LaunchInjected`
does: the real filter picked and entered `+Gaduzafa` with no click on the roster,
once the launch file was written at login delivery to stand in for a packaged
start.
