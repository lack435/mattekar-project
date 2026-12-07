# Chat receive/send

Retail 2015 `acclient.exe`, fixed base `0x00400000`; RVAs below. Signatures came
from Chorizite `ChatHooks.cs` and were confirmed live. Global-channel broadcast is
not confirmed and must not be hooked.

## Receive leaves (`bridge/src/ui_events_hook.cpp`)

| Function | RVA | Calling convention | Notes |
|---|---:|---|---|
| `ClientCommunicationSystem::Handle_Communication__HearSpeech` | `0x172070` | thiscall | local speech (`/say`), `ltt=2` |
| `ClientCommunicationSystem::Handle_Communication__HearDirectSpeech` | `0x172370` | thiscall | tells, `ltt=3` |
| `ClientSystem::AddTextToScroll` | `0x1649F0` | thiscall, `ret 0x10` | v105: hooked, display-only. Every line the client shows; published as `AC_UI_EVENT_SYSTEM_TEXT` for the system chat types. Never parse it back into semantics. |

On x86 Frida `Interceptor` callbacks for these thiscall functions expose only the
stack arguments in `args[]`; ECX (`this`) is not inserted:

```
HearSpeech(msg, name, sender_iid, ltt)
HearDirectSpeech(msg, name, sender_iid, target_iid, ltt, secret_flags)
AddTextToScroll(text, chat_type, toPlugin, windowId)
```

The structured receive leaves use `AC1Legacy::PStringBase<char>*`. Dereference the
argument once to its `PSRefBuffer`; `m_len` is at `+0x08` (including the terminator)
and byte data begins at `+0x14` (same layout as the appraisal/combat names).

## AddTextToScroll -- the one text sink (F6b, live-verified 2026-09-28)

Proved on Re by `re/tools/frida/screen_text_probe.js` (passive `Interceptor.attach`, prologue
checked first). Prologue `81 EC 48 09 00 00` (`sub esp,0x948`); first `ret` is `ret 0x10` at
`0x164D2C`, and ESP moved 16 bytes across the call, so it is thiscall with four stack words:
`(PStringBase<ushort>* text, uint chat_type, bool toPlugin, uint windowId)`. `text` is the
nonlegacy `PStringBase<ushort>`: one word pointing straight at NUL-terminated UTF-16 (no `+0x14`
header). Every call seen came from the main thread with `toPlugin` 1 and `windowId` 0. No line
carried `<Tell:...>` markup. Overloads `0x4882F0` and `0x4C3010` forward to it.

| Case (live) | Caller (ret RVA) | chat_type | Text |
|---|---|---:|---|
| `/say hello probe` | `0x0C303A` | `0x02` | `You say, "hello probe"` + LF |
| `@getproperty` (server TextboxString) | `0x08831E` (overload `0x4882F0`) | `0x00` | `Pyreal (80003CDF): PropertyInt.Level = ` + LF |
| `@setproperty` audit echo | `0x171F3E` | `0x09` | `You say on the Audit channel, "..."` |
| kit on self at full health (WeenieErrorWithString `0x04FF`) | `0x17489F` (HandleFailureEvent) | `0x1A` | `<name> is already at full health!` |
| equip refused by the server (`0x00A0`, code `0x586`) | `0x16F665` (RecvNotice_DisplayStringInfo) | `0x1A` | `The Silver Ring can't be wielded` |
| same refusal, HandleFailureEvent(`0x586`) | `0x175F89` | `0x1A` | `That item was specifically created for another race.` |

Chat type `0x1A` is the transient type: retail's centre-screen `gmSpewBoxUI`
(`RecvNotice_DisplayFinalStringInfo` `0x4D6D00`) shows only it, and the chat window also shows
it when the filter is on. Its layout (DAT `0x21000011` classic_spewbox) holds 4 lines of 450 x 18
at the top of the 3D view, newest on top, one yellow for every line, a duplicate of the newest
restarting it. The bridge flags it `AC_UI_SYSTEM_TEXT_SCREEN`, and Mattekar's Chat files it under
`screen` ("Center-screen messages"), which no default tab shows (review C9-2). The bridge publishes every type but speech and tells, whose
ordinary lines are their own chat record (`bridge/src/system_text_wire.h`, v108; the combat types since
v109; the tables below; v165: retail's Olthoi garble of a speech or tell is the exception, "Speaker
markers and the Olthoi garble" below); a Magic
line the combat parser already turned into a combat record is not repeated, nor (v109) any line
printed inside a hooked combat handler.

## Chat types by channel (P3-27c, live-verified 2026-09-30 on +Dw / +Re)

Captured passively at `AddTextToScroll` (the probe hooks over the bridge's own detour, so the
prologue reads `E9 ...`; Frida relocates the jump). ACE numbering (`ChatMessageType`); rows marked
*inferred* were not witnessed and follow ACE's enum and retail's colour table
(`ChatInterface::BuildChatColorLookupTable`, which groups 0x1F with tells, 0x21 with allegiance, and
0x1B-0x1E and 0x20 with the abuse channel). Mattekar's filter key is the last column.

| Case | Caller (ret RVA) | chat_type | Text (live) | Key |
|---|---|---:|---|---|
| `/say` | `0x0C303A`, inside HearSpeech | `0x02` | `You say, "..."` | `chat.speech` (chat record) |
| tell to self | `0x0C303A`, inside HearDirectSpeech | `0x03` | `You think, "..."` | `chat.tell` (chat record) |
| sent tell ("You tell X") | -- | `0x04` | `You tell +Retwo, "are you there"` (live 2026-10-02, +Retwo online elsewhere) | `chat.tell` |
| tell to an offline name | `0x17469B` | `0x1A` | `That person is not available now.` | `screen` |
| `/e waves` | `0x17DD69` (emote leaf) | `0x0C` | `+Re waves at the probe` | `chat.emote` |
| `@badcommand` | `0x08831E` (TextboxString) | `0x0F` | `Unknown command: badcommandxyz` | `chat.help` |
| `@help` | `0x08831E` | `0x00` | `Available help: ...` | `chat.system` (type 0 stays) |
| `/general` | `0x18B55B` (TurbineChat) | `0x1B` | `[General] <Tell:IIDString:0:+Re>+Re<\Tell> says, "..."` | `chat.general` |
| `/trade` | `0x18B55B` | `0x1C` | `[Trade] ...` | `chat.trade` |
| `/lfg` | `0x18B55B` | `0x1D` | `[LFG] ...` | `chat.lfg` |
| `/roleplay` unsubscribed | `0x174719` | `0x00` | `You are not listening to the Roleplay channel!` | `chat.system` |
| Roleplay room | -- | `0x1E` | *inferred* (HearRoleplayChat off by default) | `chat.roleplay` |
| society room | -- | `0x20` | *inferred* | `chat.society` |
| allegiance room | -- | `0x21` | *inferred* | `chat.allegiance` |
| `/f` in a solo fellowship | `0x171F3E` (channel broadcast, as the Audit echo) | `0x13` | `[Fellowship] You say, "..."` | `chat.fellowship` |
| fellowship created | `0x090811` | `0x00` | `You have created the Fellowship of ProbeFel.` | `chat.system` |
| `/f` with no fellowship | `0x17577A` | `0x1A` | `You do not belong to a Fellowship.` | `screen` |
| `/a` with no allegiance | `0x1732CD` | `0x1A` | `You are not in an allegiance!` | `screen` |
| `/a` allegiance channel | `0x18B55B` (TurbineChat, live on +Rethree 2026-10-01) | `0x12` | `[Allegiance] <Tell:IIDString:0:+Rethree>+Rethree<\Tell> says, "..."` | `chat.allegiance` |
| unknown slash command | `0x172A5B` | `0x1A` | `That is not a valid command.` | `screen` |
| `@setproperty` Audit echo | `0x171F3E` | `0x09` | `You say on the Audit channel, "..."` | `chat.channel` |
| social / abuse channels | -- | `0x08`, `0x0A`, `0x0B`, `0x0E` | *inferred* | `chat.channel` |
| appraisal | -- | `0x10` | *inferred*: appraising a creature printed no chat line; ACE uses 0x10 for "X tried and failed to assess you!" | `chat.appraisal` |
| spell words | -- | `0x11` | *inferred*: no cast completed; ACE sends them as HearSpeech with type 0x11, so they arrive as a chat record with `chat_type` 0x11 | `chat.spellcasting` |
| admin tell | -- | `0x1F` | *inferred* | `chat.tell` |
| cast refused | `0x16F665` | `0x1A` | `This spell cannot be cast on Samuel` | `screen` |

Lines the client prints inside `HearSpeech` / `HearDirectSpeech` (live: the probe saw the
`AddTextToScroll` call nested in both) are already that call's `AC_UI_EVENT_CHAT` record; the
bridge (v108) does not publish them again as system text. The exception (v165, #4694) is retail's
Olthoi garble: when the line the call printed is the garble, the bridge publishes that line as
system text in place of the chat record ("Speaker markers and the Olthoi garble" below). A room line's `<Tell:...>name<\Tell>`
link markup is stripped to the shown name before publication; since v118 the first complete link
rides along as the record's speaker (next section).

## Room speaker links (P4-8b, #2226; live-verified 2026-10-01 on +Rethree)

`re/tools/frida/screen_text_probe.js` (passive, over the bridge's detours) adds an attach on
`gmCCommunicationSystem::uiChatInterfaceProvider::OnSendToRoom` `0x18B3C0` (VA `0x58B3C0`; Chorizite
symbol, prologue `83 EC 1C 8B 4C 24 34`, first `ret 0x18` at `0x18B60A`, ESP moved 24 bytes: six stack
words) and reports every `<Tell:...>` tag an `AddTextToScroll` line carries. Lines sent from Rethree:
`/general`, `/trade`, `/lfg`, `/a` (Rethree's allegiance), `/f` (no fellowship), a tell to self and a
tell to an absent name.

- **Which lines carry links:** only the TurbineChat room lines, each printed inside OnSendToRoom
  (`AddTextToScroll` returns to `0x18B55B`): `0x1B` General, `0x1C` Trade, `0x1D` LFG and `0x12`
  Allegiance, each `[Room] <Tell:IIDString:0:+Rethree>+Rethree<\Tell> says, "..."`. The tell to self
  (`You think, ...`, `0x03`, inside HearDirectSpeech), the `0x1A` refusals (`You do not belong to a
  Fellowship.`, `That person is not available now.`) and NPC emotes (`0x0C`) carry none. A sent tell's
  `0x04` echo carries none either (live 2026-10-02, #2330: `You tell +Retwo, "are you there"`).
- **iid format:** decimal, and `0` on every live line. Retail's own serializer
  (`TextTag_IIDString::BuildStartTagData` `0x478CE0`) would write `0x%08X`, so the bridge reads either.
- **Sender id:** OnSendToRoom's stack words are `(provider, room id, wchar* sender name, wchar* text,
  0x0C, uint32* sender id)`: room ids 2 General, 3 Trade, 4 LFG, `0x800011AB` the allegiance room;
  word 5 points at `0x50000016`, Rethree's own iid. The link the client composes does not use it, so
  the iid in the line is 0. v118 published the link's iid as it is; v120 takes the real one (next
  section).
- **v118 record:** `AcSystemTextWire::StripTellMarkup` keeps the first complete tag (open tag,
  non-empty shown name, close tag; `kind:iid:name` body) as `AC_UI_SYSTEM_TEXT_SPEAKER` with
  `speaker_iid`, the shown name's UTF-8 byte span in the stripped text and the payload name. A
  `0x1A` line never carries one. Live after the bump: `/general hi` published
  `[General] +Rethree says, "hi"` with speaker `{iid 0, name "+Rethree", offset 10, length 8}`.
  A payload name holding `%` is an unformatted template (live: the Audit channel, chat type 8,
  received from another admin, `<Tell:IIDString:0:%s>+Refive<\Tell>`); the speaker then takes the
  shown name, and a link whose shown name is a template too names no speaker
  (`AcSystemTextWire::StripTellMarkup`, #2349).

## Room sender id (#2261, v120; live-verified 2026-10-02 on +Rethree)

`re/tools/frida/room_sender_probe.js` (passive attaches on OnSendToRoom and AddTextToScroll, both
prologue-checked; it types `/general`, `/trade` and `/a` itself on the main thread through
`OnChatCommand`) settled the shape and the pairing:

- **Convention:** `__stdcall`, six stack words, `ret 0x18` (ESP moved 24 bytes on every call). The
  caller is the TurbineChat DLL (return address outside acclient), and the prologue `sub esp,1Ch; mov
  ecx,[esp+34h]` loads word 5 into ECX before anything reads ECX, so no register argument: at entry
  ECX happened to hold the room id. The provider is word 0 (`0x031E671C`, the same on every call).
- **Words:** room ids 2 General, 3 Trade, `0x800011AB` the allegiance room; word 2 the sender name and
  word 3 the message, each a plain NUL-terminated `wchar_t*`; word 4 `0x0C` and word 5 a pointer to 12
  bytes whose first dword is the sender's iid (`0x50000016` on all three; static analysis reads words 4-5
  as a `tagBLOB {cbSize, pBlobData}`). Retail's body (static analysis) checks IsMessageSafe and the
  squelch list, then makes its one `AddTextToScroll` call.
- **Pairing:** each call printed exactly one line, on the same thread (the render thread, `tid` equal
  to the thread of every other AddTextToScroll), nested inside it (returns to `0x18B55B`), with the
  link's payload name equal to word 2. No AddTextToScroll ran on another thread meanwhile.
- **Bridge (v120):** `ui_events_hook.cpp` detours OnSendToRoom beside the AddTextToScroll hook (prologue
  `83 EC 1C 8B 4C 24 34` checked; on a mismatch nothing is hooked and the diag log says so). For the
  original call only, a thread-local `AcRoomSender` holds the sender id (word 5's first dword, read
  under SEH when word 4 is at least 4) and the sender name as UTF-8. A room line whose first link
  carries iid 0 and names that same sender publishes the sender id as `speaker_iid`
  (`AcSystemTextWire::ResolveSpeakerIid`); a nonzero link iid is kept; anything else stays 0. The
  detour comes out with the text hook under the render-thread park (its own depth counter).
  Live after the bump: `/general hi` published speaker `{iid 0x50000016, name "+Rethree"}` and `/a`
  the same on chat type `0x12`.
- **Not verified:** a line from another character (one client only). The word-5 iid has been seen
  only for the self speaker (the name check only keeps it off a line that names someone else).

## Emote actor (#2330, v124; live-verified 2026-10-02 on +Rethree)

`re/tools/frida/emote_sender_probe.js` (passive attaches on HearEmote and AddTextToScroll, both
prologue-checked; it types `/e waves at probe2330` itself through `OnChatCommand`):

- **`ClientCommunicationSystem::Handle_Communication__HearEmote` `0x17D9B0`** (the Chorizite entrypoint;
  static analysis agrees): prologue `83 EC 20 8B 44 24 24` (`sub esp,20h; mov eax,[esp+24h]`, then
  `CanHear(this, id, 0x0C)`); thiscall, three stack words, `ret 0x0C` (ESP moved 12 bytes):
  `(uint32 sender id, AC1Legacy::PStringBase<char>* sender name, AC1Legacy::PStringBase<char>* text)`.
  Each string is one word pointing at its ref buffer `{vtable, refcount, length incl. NUL, capacity,
  hash 0xFFFFFFFF}`, the 8-bit text at `+0x14`. Live: id `0x50000016`, name `+Rethree`, text
  `waves at probe2330`; its one AddTextToScroll call (ret `0x17DD69`, type `0x0C`, same thread, nested)
  printed `+Rethree waves at probe2330`. Its caller is `CM_Communication::DispatchUI_HearEmote`
  (ret `0x2A5AC8`).
- **Composition (static):** `<name> <text>`, or `<name><text>` when the text starts with an apostrophe;
  `HearSoulEmote` `0x17DDF0` appends `^` (and returns early for the player's own id) and calls HearEmote,
  which trims retail's trailing speaker marker before printing and may garble the line ("Speaker markers"
  below).
- **Bridge (v124):** `ui_events_hook.cpp` detours HearEmote beside the text hook (prologue checked; a
  mismatch hooks nothing and says so in the diag log). For the original call only, a thread-local
  `AcEmoteActor` holds the id and the name as UTF-8 (marker dropped). A `0x0C` line that starts with that
  whole name (then a space, an apostrophe or the end) publishes it as `AC_UI_SYSTEM_TEXT_SPEAKER`
  (`AcSystemTextWire::FindEmoteActor`): offset 0, the name's length, the actor's id. Live after the bump:
  `/e waves at the bracket check` published speaker `{iid 0x50000016, name "+Rethree", offset 0, length 8}`.
- **Not verified:** another character's emote, a soul emote, an NPC emote (whether ACE sends those through
  HearEmote at all).

## Speaker markers and the Olthoi garble (#4694; static, live symptom 2026-11-23)

`HearSpeech` `0x172070`, `HearDirectSpeech` `0x172370` and `HearEmote` `0x17D9B0` share one rule on the
sender name:

- a `^` anywhere in the name: trim trailing `^`, and never garble;
- else a `&` anywhere: trim trailing `&`; the speaker is an Olthoi;
- garble when the speaker's `&` differs from `CPlayerSystem::IsOlthoi` `0x560F80` (static, no arguments),
  unless PlayerDesc bool `0x81` is set: the words become `GetRandomOlthoiText` `0x682710` (an Olthoi speaker)
  or `GetRandomHumanText` `0x682870`, printed as `"%s %s\n"` (name, words) in the call's chat type. A
  garbled tell prints whatever its target.

Live: a Baby Olthoi's speech reached Mattekar as `[Baby Olthoi&]: Daddy, daddy!` (the raw name and the hidden
words) while retail printed `Baby Olthoi hisses some kind of threat.`. Since #4694 (v165) the bridge strips the marker
the same way (`AcSystemTextWire::StripSpeakerMarker`, also on the emote actor) and keeps the first line the
client prints inside a speech call; when that line is the garble (`FindGarbledSpeech`) it publishes it as
system text of the call's type, naming its speaker at offset 0 with the sender id, instead of the chat record.

A sent tell's echo (`0x04`) carries no link and no id; Mattekar's chat log reads the recipient from
`You tell <name>, ...` itself (`FAcChatLog::AddSystem`), so its name starts a tell but cannot select.

A solo fellowship can be created without a UI: `CM_Fellowship::Event_Create` `0x2A7700` (cdecl
`(AC1Legacy::PStringBase<char>* name, int shareXp)`; the bridge's social mailbox uses it), with the
AC1Legacy constructor `0x08C3E0` and the AC1Legacy destructor `0x1ABB30`, called on the main
thread. Never release a legacy string with `0x0011B0` (below): see `legacy_pstring.h` (#2147).

A use-on the bridge dispatches (`USE_SOURCE_ON_TARGET`) prints three 0x1A lines, live 2026-09-29:
`ItemHolder::TargetCompatibleWithObject` (`0x188350`, called with its last argument 1) prints
"Using the <item> on <target>", `ClientUISystem::UseObject` (`0x165750`) prints "Choose a target for
the <item>", and `ItemHolder::TargetAcquired` (`0x189D20`) prints "Using the <item> on <target>"
again. The first two replay steps the player already took in Mattekar's own target mode, so the
bridge publishes neither (`AcBridge_BeginQuietSystemText`); TargetAcquired's line stands.

The client prints every UpdateHAR as a type-0 `Guests: ...` line (`HAR_Dump`). The replies to the
bridge's own guest-list queries (its 60 s poll and the query after a Property-tab access change)
are dispatched inside `AcBridge_BeginQuietSystemText`, so only a player-typed `/house guest list`
reaches Chat (re/offsets/housing.md, "Quiet dump").

## Combat lines and long lines (#2023, #2024; live-verified 2026-09-30 on +Dw)

`re/tools/frida/combat_text_probe.js` hooks `AddTextToScroll` and the combat handlers passively
(over the bridge's own detours) and reports, for every line, the handlers active on the thread and
the caller's return RVA. +Dw meleed a Drudge Skulker with `@attackable on` (hits and evasions both
ways), killed one with `@castspell 5355` (Nether Bolt VII), was killed by one after `@harmself`,
used `@smite +Dw`, `@smite all`, a 240-character `/general`, a 230-character tell to self,
`@acehelp` and `@acecommands`. All lines came from the main thread.

| Handler (hooked) | Its caller (ret RVA) | Line printed inside it | Caller of AddTextToScroll | chat_type |
|---|---|---|---|---:|
| `HandleAttackerNotificationEvent` `0x16C160` | `0x15C5CA` | "You graze Drudge Skulker for 1 point of bludgeoning damage!", "Critical hit!  You graze ..." | `0x16C4C3` | `0x16` |
| `HandleDefenderNotificationEvent` `0x16D670` | `0x15C68C` | "Drudge Skulker grazes your foot for 2 points of bludgeoning damage!", "Critical hit! Drudge Skulker bashes your upper arm ..." | `0x16E25C` | `0x15` |
| `HandleEvasionAttackerNotificationEvent` `0x16D4F0` | `0x15C71A` | "Drudge Skulker evaded your attack." | `0x16D5C5` | `0x16` |
| `HandleEvasionDefenderNotificationEvent` `0x16D370` | `0x15C6D3` | "You evaded Drudge Skulker!" | `0x16D465` | `0x15` |
| `HandleVictimNotificationEvent` `0x16D160`, killer | `0x15C7CB` | "Drudge Skulker's last strength withers before you!" | `0x08831E` via `0x16D21F` | `0x00` |
| `HandleVictimNotificationEvent` `0x16D160`, victim | `0x15C7B2` | "The force of Drudge Skulker's assault flattens you!"; after `@smite +Dw` "You died!" | `0x08831E` via `0x16D21F` | `0x00` |
| `HandlePlayerDeathEvent` `0x16D070` (not hooked) | `0x15C799` | none | -- | -- |

- Every 0x15/0x16 line seen was printed inside a hooked handler, and each handler printed exactly
  its own line. The killer and victim sentences are type 0, so before v109 each reached Chat twice
  (the combat-text record and a `chat.system` line: seen live for "You died!"), and the victim's
  was filed as outgoing. v109 holds back every line printed inside a hooked handler and marks the
  prose record outgoing only for the `0x15C7CB` caller.
- No line of types 0x06/0x15/0x16 was seen outside the handlers in this run. By ACE's source they
  come through `Handle_Communication__TextboxString` (`0x181570`, not a combat handler): periodic
  damage and heal/harm over time 0x06, fall damage 0x06, Dirty Fighting 0x06, bleed 0x16. v109
  publishes them as system text (not witnessed live).
- "Ack! You killed yourself!" (type 0, ret `0x172B2A` from `0x2A48E7`) and the bystander
  "X was killed by Y" line print outside every handler and stay `chat.system`. `@smite all` sends no
  killer notification (ACE's Smite passes no damager).
- Long lines: `AddTextToScroll` carries them whole. `@acehelp` printed 378 UTF-16 units and
  `@acecommands` more than 8,192 in one call (type 0, inside TextboxString); the `/general` line
  291 (markup included) and the tell echo 243. Retail sets no chat input limit, and ACE none on
  what it relays; the bridge (v109) keeps 2048 bytes per line.

## Attack conditions and long sent lines (#2097, #2096; live-verified 2026-09-30 on +Dw)

`combat_text_probe.js` logs the attacker/defender handlers' `critical` flag and `__int64 conditions`
(thiscall stack args: attacker `[5]` critical, `[6..7]` conditions; defender `[6]`, `[7..8]`). +Dw
(Recklessness and Sneak Attack trained through the bridge's character mailbox, TRAIN_SKILL) meleed
idle Drudge Skulkers at power 0.5, then from behind one standing still (`@attackable off`, the same
heading, 1 m behind it):

| conditions | critical | Line printed inside the attacker handler (one `AddTextToScroll`, `0x16C4C3`, type 0x16) |
|---:|---:|---|
| `2` | 0 | "Recklessness! You graze Drudge Skulker for 1 point of bludgeoning damage!" |
| `6` | 0 | "Sneak Attack! Recklessness! You graze Drudge Skulker for 1 point of bludgeoning damage!" |
| `4` | 0 | (v110 ring record, seq 639; power off the 0.1-0.9 band) |
| `0` | 1 | "Critical hit!  You graze Drudge Skulker for 4 points of bludgeoning damage!" |

- The words are part of the hit line itself, never a line of their own; the high dword was 0 in
  every call. Bits are ACE's `AttackConditions`: 1 critical protection, 2 recklessness, 4 sneak
  attack, 8 overpower.
- The attacker handler builds the prefix in check order (`0x16C160`): critical `0x16C369` push
  `0x7D05EC` "Critical hit!  " (two spaces, assigned), then appended bit 8 `0x16C38D` `0x7D05E0`
  "Overpower! ", bit 4 `0x16C3AA` `0x7D05D0` "Sneak Attack! ", bit 2 `0x16C3C7` `0x7D05C0`
  "Recklessness! ", then the format `0x16C3F5` `0x7D0598` "You %s %s for %d point%s of %sdamage!";
  bit 1 appends `0x16C40C` `0x7D0540` " Your target's Critical Protection augmentation allows them
  to avoid your critical hit!".
- The defender handler (`0x16D670`): `0x16D8BF` `0x7D07E8` "Critical hit! ", `0x16D8DD` "Overpower! ",
  `0x16D936` "Sneak Attack! ", `0x16D98F` `0x7D07DC` "Reckless! "; bit 1 appends `0x16E1AA` `0x7D0760`
  " Your Critical Protection augmentation allows you to avoid a critical hit!" behind a `test bl,bl`
  at `0x16E192` (not traced; Mattekar shows the sentence whenever bit 1 is set). The defender side,
  Overpower and critical protection rest on this disassembly (not witnessed: no creature landed one).
- v110 carries the low bits on `AcUiCombat.attack_conditions`; Chat's `FormatCombat` puts the words
  ahead of Mattekar's hit sentence in the same order ("Critical hit! " with one space). Spell lines
  (ACE's F7E0 text: "Critical hit! ", "Sneak Attack! ", "Overpower! ") set the same bits from their
  prefixes.
- Long sent lines (v110, 2047-byte command): a `/say` of 2042 characters, a 1,000-character
  fellowship line (`/f`) and a 1,000-character tell arrived whole. A TurbineChat channel line
  (`/general`) of more than 255 characters is refused with "That is not a valid command." (type
  0x1A); 255 goes through. ACE sends that sentence only from its help command, so the refusal is
  most likely the client's own (not traced). Mattekar's entry therefore allows the 2047-byte cap for
  every command and leaves the channel limit to the client, as retail does.

## Spell hits and their projectiles (#2409 slice B, v129; live-verified 2026-10-04 on +Rethree)

A spell hit reaches the client only as a Magic line (chat type 0x07, through the TextboxString
leaf): "You burn Mud Golem for 24 points with Flame Bolt I." ACE words it from the spell's damage
type and the share of health taken (`Strings.GetAttackVerb`: slash mangle/slash/cut/scratch, pierce
gore/impale/stab/nick, bludgeon crush/smash/bash/graze, cold freeze/frost/chill/numb, fire
incinerate/burn/scorch/singe, acid dissolve/corrode/sear/blister, electric blast/jolt/shock/spark,
health deplete/siphon/exhaust/drain, nether eradicate/wither/twist/scar; plural on a line about you;
"hit" for none). Seen: Flame Bolt I "scorch"/"burn", Frost Bolt I "freeze", Tectonic Rifts "crush",
Flame Volley III "burn"/"incinerate". The client's spell table carries no damage type; the verb is
the only source on the wire.

Neither the line nor the killer's prose names the creature's object. The spell projectile does:

| Function | RVA | Shape |
|---|---|---|
| `SmartBox::HandlePlayScriptType` | `0x520B0` (VA `0x4520B0`) | thiscall(this; NetBlob*, uint object_id, PScriptType, float speed), `ret 0x10`; prologue `56 57 8B 7C 24 10 8B F1`, byte before `0x90` |

ACE's `GameMessageScript` (0xF755) lands here: a projectile plays Launch (4) when it flies and
Explode (5) when `SpellProjectile.ProjectileImpact` runs. On a creature hit the client handles the
Magic line (or the killer's line) first and that projectile's Explode 3-6 ms later, in the same
batch, in order: a bolt, a three-projectile volley (three lines, three explosions, each line right
before its own) and a ring (a kill line, then its explosion; the misses exploded together later with
no line). War bolts carry no TargetEffect, so no script plays on the creature itself. The exploding
projectile's position (read live from the object table at its Explode) stood 0.6-0.9 m short of the golem it hit and
2+ m from its namesakes. `bridge/src/spell_hit_target.cpp` resolves the line's creature as the one
of that name nearest the explosion (spell_hit_target.h has the rules).

## Estimated effects (#2345; S0 live-verified 2026-10-05 on +Rethree, one client)

Probe: `re/tools/frida/estimated_effects_probe.js` (passive attaches on `HandlePlayScriptType`
`0x520B0` above and `ClientSystem::AddTextToScroll` `0x1649F0`, both behind the bridge's MinHook
`E9`; it casts its plan itself from EndScene, because `run_frida_probe` holds the MCP session for
its whole window). The runs below cast through the raw leaf `CM_Magic::Event_CastTargetedSpell`
`0x2A3E60`, which left `m_cBusy` at -20 (magic-cast.md: the leaf skips the busy increment); the
probe now calls `ClientMagicSystem::FreeHandsAndCastSpell` `0x167C90` thiscall
`(ClientMagicSystem* @0x47144C; spell, target)`, prologue `A1 58 DA 83 00`, which was live-checked
busy-neutral (-20 -> -19 on the cast -> -20 after UseDone). Targets were `@create drudgeskulker`; the resister was one given
`@modifyskill MagicDefense 2000` after an appraise.

What a cast plays (args as the detour sees them; `result` 1 = processed every time):

| Cast (on a drudge unless noted) | Magic line (0x07) | Script: object, PScriptType, speed |
|---|---|---|
| Fire Vulnerability Other I / II / III / IV / V / VI | "You cast X on Drudge Skulker[, surpassing Y / refreshing X]" | target, 44, 0.05 / 0.2 / 0.4 / 0.5 / 0.6 / 1.0 |
| Fire Vulnerability Other III onto V | "..., but it is surpassed by Fire Vulnerability Other V" | target, 44, 0.4 (still plays) |
| Imperil Other I / VI | as above | target, 56, 0.05 / 1.0 |
| Light Weapon Ineptitude Other VII | "You cast ... VII on Drudge Skulker" | target, 19, 1.0 |
| Nullify Life Magic Other (0x7C1) | "You cast Nullify Life Magic Other on Drudge Skulker and dispel: Fire Vulnerability Other V, Fire Vulnerability Other III, and Fire Vulnerability Other IV." | target, 146, 1.0 |
| Fire Vulnerability Other I on the resister | "Drudge Skulker resists your spell" | none |
| Strength Self VI / Self I onto VI | "You cast Strength Self VI on yourself" / "..., but it is surpassed by Strength Self VI" | you, 6, 1.0 / 0.05 |
| Incantation (VIII) of Fire Vulnerability / Imperil Other | "Your spell fizzled." | you, 81, 0.5 (the fizzle) |

- **TargetEffect only on landing.** A resist plays nothing on the target; a fizzle plays 81 on the
  caster. An "Other" cast plays no CasterEffect (the DAT `caster_effect` is 0 for all of these). A
  landed-but-surpassed cast still plays the full TargetEffect, so a third party cannot tell it from
  a cast that took hold.
- **Speed = the first scarab** in the DAT formula (ACE `SpellFormula.Scale`): I 0.05 (lead), II
  0.2, III 0.4, IV 0.5, V 0.6, VI 1.0 (pyreal), VII 1.0 (platinum, seen); VIII (mana scarab 193)
  is 1.0 by the same table but fizzled here (Life Magic 381), so not seen live. VI-VIII collapse.
  `datpipe export-spell-table` carries the formula, so the speed per spell is computable offline.
- **Ordering.** The caster's "You say, ..." (0x11) prints on the cast; the Magic line and the
  script then arrive in one batch, the line first and the script 0-6 ms after it (12 of 12 casts).
  A third party should get the script only: inferred from ACE (`DoSpellEffects` broadcasts the
  script with `EnqueueBroadcast` to everyone who can see the target; the line is sent to the
  caster's session alone), not yet seen on a second client (deferred below).
- **QUEUED (4).** Statically (acclient.exe read off disk, not traced live): when `CObjectMaint::GetObjectA(object_id)` is
  null the handler calls `QueueBlobForObject` and returns 4 without playing; the queued blob is
  handled again once the object is created, so the same detour sees the same script a second time.
  Not seen live (every target was already known). Record only non-QUEUED calls (S2's ring).
- **Augmentation calibration.** Strength Self VI's own effect read `duration_seconds` 2700.0
  (`read_magic`), equal to the DAT duration 2700: this character's casts are unaugmented. An
  augmented caster's wire duration would exceed the DAT; only own effects show it.
- **Ambiguity census** (`tools/spell_effect_census.py` over the 6266-spell table; harmful, timed,
  cast-on-others spells): 117 families on 49 TargetEffects; 26 families are alone on theirs (Fire
  Vulnerability 44 among them), 65 of 117 share with at most two others; the worst are 29 (13
  skill-ineptitude families), 21 (11), 27 (10), 9 (8), 7 and 19 (5 each); Imperil 56 shares with
  Bludgeoning Vulnerability. Counting buffs too: 429 families on 81 effects, 18/20/26 carry 39-43
  each. Within one family, up to 5 DAT spells (levels plus item/creature variants) share one speed.

For S1 (own casts): the Magic line names the spell exactly but the target only by display name, so
it cannot pick one of several same-named creatures. S1 (no protocol change) binds it to the object
the player cast on (the selection the cast was issued against), checking the name matches; S2's
script ring can then bind it exactly, to the object of the script that follows the line 0-6 ms
later (a landed cast always plays one, surpassed included). A line with no script ("resists",
"fizzled") changes nothing. Start the clock at the line, and take the duration from the DAT export (no augmentation seen). "surpassing"
replaces, "refreshing" restarts, "but it is surpassed by" keeps the stronger, "resists" and
"fizzled" add nothing, "and dispel: A, B, and C" removes the listed spells. For S2 (observed): a
script is a family guess at best -- unique for 26 harmful families, otherwise a list; the level is
exact for I-V and ">= VI" above (take the shortest candidate duration, per the plan); drop QUEUED
returns, and ignore 81 (fizzle) and other non-enchantment scripts by filtering to TargetEffects
present in the export. The datpipe export cannot run while the client holds the DATs open; copy
the four `.dat` files and point `--dat` at the copy.

S2 (protocol v134): the detour above records every non-QUEUED call into the `AcScriptTypeEvents`
ring (object, PScriptType, speed, GetTickCount); `read_radar` shows the newest as `script_types`. UE
pairs an own Magic line with the first script of its spell's TargetEffect on an object of the named
target within 0.5 s (exact iid; S1's selection binding is the fallback), and with All Observed maps an
unclaimed script through spell_effects.json (now with `speed` and `school`) to its families.

S3 (live 2026-10-05, +Rethree): Strength Self I's own effect read `source_iid` = the player and
`duration_seconds` 1800.0 = the DAT 1800, so UE's own-cast factor logged x1.0 (unaugmented). ACE lengthens
every spell a player casts by 20% per Archmage's Endurance (max 5) except weapon and damage-over-time
spells (`EnchantmentManager`), so the factor applies to own casts on others too; the export has no DoT flag,
so an augmented caster's DoT estimate runs long. A `@smite`-killed drudge left the nameplate roster at once
(dead creatures are not radar-showable), so its estimate went with it.

Item spells (#2661, live 2026-10-05, +Rethree): Blood Loather I cast on a `@create drudgeskulker`
(magic stance) printed "You cast Blood Loather I on Knife" -- the line names the creature's wielded
weapon, never the creature -- and played script 58 at 0.05 on the knife (0x80003412), whose v95
child attachment names the drudge as its parent. ACE redirects every harmful weapon/shield item spell
cast on a creature to its wielded item (Blood/Spirit Loather, Turn Blade, Leaden Weapon, Lure Blade,
Hermetic Void, and Brittlemail/bane debuffs onto a shield); with no wielded item it prints "You fail
to affect ..." and plays nothing. UE maps an item's script to its wielder through the attachment
channel and pairs an item line (no creature of the named target) with a script on the wielded item
of a recent selection; observed scripts on a wielded item go on the wielder's plate.

Deferred (needs a second client, +Re): (1) +Rethree casts Strength Other I and VI on +Re while
+Re runs this probe with an empty plan: confirm +Re sees script 6 (the DAT target_effect of
Strength Other I 0x1 and VI 0x539) at 0.05 / 1.0, with its own "X cast Strength Other ... on you"
line, and that +Re's own effect reads `duration_seconds` 1800 / 2700; (2) +Re casts Fire Vulnerability Other I and VI on a drudge next to
+Rethree while +Rethree runs this probe with an empty plan: confirm the third-party script
(44, 0.05 / 1.0) arrives with no Magic line, and that +Rethree sees nothing on a resist.

## Chat colours (P3-27c; read from acclient.exe 2026-09-30)

`ChatInterface::BuildChatColorLookupTable` fills all 0x22 types with the default colour, then
sets each group. The colours are not in the DAT: they are static RGBA floats in acclient.exe
`.data`, one 16-byte entry each at VA `0x81D4B8` to `0x81D588`. Mattekar's `chat.*` theme tokens (schema 6)
use them, with the liberties in the last column; high contrast mixes each a quarter toward white.

| VA | Retail colour | Chat types | Token (normal value when it differs) |
|---|---|---|---|
| `0x81D588` | `#80ff7f` (default) | 0, 1, 0x10, 0x14, 0x17-0x19 | `chat.system`, `chat.appraisal` |
| `0x81D4C8` | `#ffffff` | 2 | `chat.speech` |
| `0x81D568` | `#d2d2c8` | 0x0C | `chat.emote` |
| `0x81D4D8` | `#ffff3f` | 3, 0x0A, 0x13, 0x1F | `chat.tell`, `chat.fellowship` (0x0A: `chat.channel`) |
| `0x81D4E8` | `#d2d264` | 4, 0x0B (sent) | `chat.tell` (`#ffff3f`: a sent tell shares the tell's colour) |
| `0x81D538` | `#ff9696` | 8, 9 | `chat.channel` (also 0x0A, 0x0B, 0x0E) |
| `0x81D578` | `#ee921e` | 0x12, 0x21 | `chat.allegiance` |
| `0x81D558` | `#b4dcf0` | 0x0E, 0x1B-0x1E, 0x20 | `chat.general`, `trade`, `lfg`, `roleplay`, `society` |
| `0x81D508` | `#ff3f3f` | 6, 0x0F, 0x15 | `chat.help`, `chat.combatIncoming` (`#ff5c5c`: 4.25:1 is too dark) |
| `0x81D518` | `#f57572` | 0x16 | `chat.combatOutgoing` |
| `0x81D528` | `#3fbfff` | 7, 0x11 | `chat.magic`, `chat.spellcasting` |
| `0x81D548` | `#3fdcdc` | 0x0D | `chat.advancement` |
| `0x81D4F8` | `#ff7fff` | 5 | `chat.systemEvent` |
| `0x81D4B8` | `#ff0000` | 0x1A | `chat.refusal` (`#ff4d4d`: 3.70:1 is too dark) |

Combat direction (retail's combat system): "You evaded ..." is 0x15 (attacks on you) and
"... evaded your attack" 0x16 (yours). Contrast is measured on the chat log's ground,
`color.panelInset` at 0.92 over white.

## InventoryServerSaveFailed (game event 0x00A0; live-verified 2026-09-28)

`UIQueueManager::ProcessNetBlobData` handles it at `0x15C00F..0x15C0B7`: the object is the
pending request's iid when one is pending (global `0x871ED4`), else the message's; it calls
`ACCWeenieObject::ServerSaysAttemptFailed` `0x18F910` (thiscall `(this, uint code, uint 1)`,
`ret 8`, prologue `81 EC B4 00 00 00`), which shows "The <item> can't be wielded" (type `0x1A`)
and raises `ECM_Item::SendNotice_ServerSaysAttemptFailed` `0x293860` (iid) from inside itself
(`0x18FCA1`), whose listener `CPlayerSystem::RecvNotice_ServerSaysAttemptFailed` `0x15F1B0` the
bridge hooks. Then, unless the code is one of `0x43E 0x46A 0x4CF 0x3EF 0x2B 0x1E 0x4CE`, it calls
`ClientCommunicationSystem::HandleFailureEvent` `0x172760` `(code, "")`, which composes the
code's sentence (`0x586` -> type `0x1A` "That item was specifically created for another race.").
The bridge (v105) detours `0x18F910` to record the code beside the notice's iid; the operation's
result carries it in `native_error`.

## Send path (`bridge/src/input_apply.cpp`)

| Function/data | RVA | Notes |
|---|---:|---|
| `ClientCommunicationSystem::GetCommunicationSystem` | `0x16F230` | `__cdecl`; prologue `A1 FC 17 87 00 C3` (returns the singleton). |
| `ClientCommunicationSystem::OnChatCommand` | `0x1821A0` | thiscall `(this, PStringBase<ushort>*, command_source)`; pass command source `0`. |
| `PStringBase<ushort>::PStringBase(const ushort*)` | `0x002730` | thiscall constructor for the command string. |
| `PStringBase<T>::~PStringBase()` | `0x0011B0` | Template-folded thiscall destructor for the NONLEGACY strings (the word points at the text; it releases `[word-0x14]`). Wrong for an `AC1Legacy::PStringBase<char>`, whose word points at the ref-buffer head: there it decrements the dword 0x10 bytes before the buffer, in a neighbouring heap block, and leaks the string (#2147). |
| `AC1Legacy::PStringBase<char>::~PStringBase()` | `0x1ABB30` | thiscall; decrements `[buffer+4]` and calls the buffer's deleting destructor at zero. Pair it with the legacy constructor `0x08C3E0`. |

Nonlegacy `PStringBase<ushort>` is one pointer to null-terminated UTF-16 data (no
`+0x14` header, unlike the legacy receive strings). Call on the D3D `EndScene`
thread; length-cap and null-terminate the payload before constructing the PString. Since v110
the command is up to 2047 UTF-8 bytes (`AC_CHAT_COMMAND_MAX`), converted to UTF-16 by
`bridge/src/chat_command_wire.h`.

## Not confirmed

- `Handle_Communication__ChannelBroadcast` candidate RVA `0x171960` did not fire for
  a `/general` probe. Do not hook it until a real server channel message is
  witnessed with sane `{channel, sender_name, text}` arguments.
- Soul-emote, transient, and textbox-string leaves are Chorizite-only (HearEmote itself, the emote
  line's caller, is hooked since v124: "Emote actor" above).
- Transient strings from the server (`Handle_Communication__TransientString` `0x17E170`,
  `push 0x1a`) reach `AddTextToScroll` as type `0x1A` by the static trace; not yet witnessed live.
