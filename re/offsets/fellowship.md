# Fellowship

ADR 0034 fellowship source and actions (`bridge/src/social_capture_gather.cpp`,
`social_capture_operations.cpp`) and the
ADR 0026 world-map decision. 2015 retail client; Chorizite supplies secondary
symbol names and signatures only.

## No world-map fellow markers

The client fellowship system owns member identity, name, level, sharing flags, and
vitals, but has no member cell, global coordinates, map-validity bit, timestamp,
update sequence, or generation (the single `Fellow` type used for every member has
no position or freshness state). The nearby-player radar path has only
loaded-object, player-relative positions and is not a whole-world fellowship
source. Recorded in `docs/adr/0026-native-world-map.md`.

## Owner and lifetime

`ClientFellowshipSystem::GetFellowshipSystem` (RVA `0x169E30`) returns the
singleton. Its active `CFellowship*` is at `+0x10`; null outside a fellowship. A
server-authored disband calls `ClientFellowshipSystem::DeleteFellowship`, which
clears it.

| Function | VA | RVA | Convention |
|---|---:|---:|---|
| `ClientFellowshipSystem::GetFellowshipSystem` | `0x00569E30` | `0x169E30` | cdecl |
| `ClientFellowshipSystem::OnEndCharacterSession` | `0x00569E40` | `0x169E40` | thiscall |
| `ClientFellowshipSystem::Handle_Fellowship__UpdateFellow` | `0x00569E60` | `0x169E60` | thiscall |
| `ClientFellowshipSystem::Handle_Fellowship__FullUpdate` | `0x0056A160` | `0x16A160` | thiscall |
| `ClientFellowshipSystem::DeleteFellowship` | `0x0056AB50` | `0x16AB50` | thiscall |
| `Fellow::UnPack` | `0x005BAC10` | `0x1BAC10` | thiscall |
| `FellowshipSystem::GetExperienceProportion` | `0x005BACC0` | `0x1BACC0` | cdecl |
| `FellowshipSystem::GetEvenSplitXPPctg` | `0x005BACE0` | `0x1BACE0` | cdecl |
| `CM_Fellowship::Event_AssignNewLeader` | `0x006A6ED0` | `0x2A6ED0` | cdecl |
| `CM_Fellowship::Event_ChangeFellowOpeness` | `0x006A6FA0` | `0x2A6FA0` | cdecl |
| `CM_Fellowship::Event_Dismiss` | `0x006A7070` | `0x2A7070` | cdecl |
| `CM_Fellowship::Event_Quit` | `0x006A7140` | `0x2A7140` | cdecl |
| `CM_Fellowship::Event_Recruit` | `0x006A7210` | `0x2A7210` | cdecl |
| `CM_Fellowship::Event_UpdateRequest` | `0x006A72E0` | `0x2A72E0` | cdecl |
| `CM_Fellowship::Event_Create` | `0x006A7700` | `0x2A7700` | cdecl |
| `CM_Fellowship::SendNotice_FellowshipRequest` | `0x006A75B0` | `0x2A75B0` | cdecl |
| `CM_Character::SendNotice_AbortConfirmationRequest` | `0x006A3280` | `0x2A3280` | cdecl |
| `CM_Character::Event_ConfirmationResponse` | `0x006A2030` | `0x2A2030` | cdecl |
| `ACCWeenieObject::IsPlayer` | `0x0058D6C0` | `0x18D6C0` | thiscall |

Create builds its legacy narrow name with
`AC1Legacy::PStringBase<char>::PStringBase(const char*)` (RVA `0x08C3E0`) and releases it
with the AC1Legacy destructor (RVA `0x1ABB30`). The nonlegacy `0x0011B0` used by the chat
path is the wrong destructor for this layout (#2147; `bridge/src/legacy_pstring.h`).

## Layout

Active `CFellowship` fields:

```text
+0x0c PackableHashTable bucket pointer
+0x10 bucket count
+0x14 member count
+0x18 fellowship name
+0x1c leader object id
+0x20 share XP
+0x24 even XP split
+0x28 open fellowship
+0x2c locked
```

Each `PStringBase<char>` field is one pointer to a retail shared buffer: validated
byte count (including the terminator) at `+0x08`, narrow characters at `+0x14`
(same for the Fellowship name, every Fellow name, and the invitation name).
Capture fails closed if the pointer, length, or terminator is malformed and never
scans beyond the source allocation.

Each table node begins with the member object id at `+0x00`, then the inline
0x30-byte `Fellow` at `+0x04`; the next-node pointer is at `+0x34`:

```text
Fellow +0x00 PackObj/vtable
       +0x04 member name
       +0x08 level
       +0x0c cached CP
       +0x10 cached luminance
       +0x14 share-loot flags
       +0x18 max health
       +0x1c max stamina
       +0x20 max mana
       +0x24 current health
       +0x28 current stamina
       +0x2c current mana
```

`Fellow::UnPack` consumes the ten 32-bit numeric fields (0x28 bytes) plus the
member name; the member object id is the surrounding hash key.

The retail roster is not separately sorted: `gmFellowshipUI::Update` walks the hash
table from its first bucket through each bucket chain, so the same bounded walk
preserves client order.

## Live vitals (#2401)

The client's `Fellow` vitals change only when the server sends a fellow's update
(`Handle_Fellowship__UpdateFellow`, or a full update). ACE sends a fellow's vitals
(`Fellowship.OnVitalUpdate`, from the player tick after a regen or vital change) only to
members whose server-side `FellowshipPanelOpen` flag is set, and only the retail pane sets
it: `gmFellowshipUI::OnVisibilityChanged` calls `CM_Fellowship::Event_UpdateRequest(visible)`
(`0x6A72E0`, cdecl `bool(int)`); a request with 1 also gets a full update back. Mattekar
never shows that pane, so the record stayed at the vitals of the last full update.

The bridge (`social_capture.cpp`, `AcBridge_FellowshipVitalsRequestDue` in
`social_channel.h`) calls `Event_UpdateRequest(1)` once per character session while the
player is in a fellowship, and again after leaving and rejoining (a refused send retries
after 2 s). It never sends 0. Proven on one client
(`social_fellowship_vitals_request_probe.js`): with the flag off a `@sethealth` never
reached the player's own record; after the request a full update arrived at once and each
regen tick followed (published `current_health` 43, 44, 45, 46 over 21 s after
reinjection).

## Actions and invitation lifecycle

The retail buttons call the semantic event functions above; they never build
packets. Arguments:

| Action | Argument |
|---|---|
| assign leader, dismiss, recruit | target object id |
| change openness | zero for closed, nonzero for open |
| quit | zero |
| disband | one, through the same `Event_Quit` function |
| create | legacy narrow Fellowship name plus the current Share XP option |

- `gmFellowshipUI::DismissFellow`, `AssignLeadershipToFellow`, and the main button
  listener dispatch directly after local eligibility checks; there is no second
  confirmation dialog.
- The retail Open/Close button writes its copied UI state optimistically before
  dispatch. Mattekar waits for the authoritative `ClientFellowshipSystem` snapshot
  instead (ADR 0034).
- Recruit re-checks `ACCWeenieObject::IsPlayer` on the still-current selected
  object immediately before `Event_Recruit`.
- An incoming request reaches `SendNotice_FellowshipRequest` with the inviter name
  and a server context id. The response is
  `CM_Character::Event_ConfirmationResponse(4, context_id, accepted)`. A type-4
  Abort Confirmation notice closes and clears the pending request: the typed
  cancellation/expiry edge, no chat parsing needed.
  `ClientUISystem::Handle_Character_ConfirmationDone` (`0x564F20`) calls the abort
  notice for every type; ACE sends ConfirmationDone when an unanswered request
  expires (30 s), and never once it has been answered. Retail's `gmFellowshipUI`
  zeroes its context before sending the response, whatever the send returns.
- **#2414 (bridge):** besides an answer the send accepted, the pending request ends
  when the player is in a fellowship (joined by any path: the server sends nothing
  to end an answered request, so before #2414 an answer the bridge did not clear
  stayed published while the player was a fellow, and every further answer was
  refused), and after a 60 s fallback with no ConfirmationDone
  (`AC_BRIDGE_FELLOWSHIP_INVITE_EXPIRY_MS`, `bridge/src/social_channel.h`). An answer
  whose send returned false keeps the request (it may not have gone), for a retry.
- `CM_Fellowship::Event_UpdateRequest` is unrelated to accepting an invite: the pane
  sends it when its visibility changes.
- Multi-member target actions and the invitation response are statically
  identified but not yet exercised live (needs a second live character).

## Recruit refusals (#2455)

ACE refuses a recruit with a `GameEventWeenieError` (or `WeenieErrorWithString`) to
the recruiter, besides any chat line: `0x417` the target ignores fellowship requests
(`Player.FellowshipRecruit`, checked first, with the Fellowship-channel line "X is not
accepting fellowship requests."), `0x41E` full, `0x518` locked (with the name), `0x4DB` declined
(`AddConfirmedMember`). "Is already a member of a Fellowship" and "is busy" are chat
lines only, with no code. Retail also defines `0x418`-`0x41C` and `0x4DC` (timeout).
`0x41D` (not the leader of a closed fellowship) also answers openness and dismiss, so the
bridge does not take it as a recruit's refusal (it refuses that recruit itself first).

Proven live on one client (`re/tools/frida/social_fellowship_recruit_refusal_probe.js`,
2026-10-04): with the player's own `IgnoreFellowshipRequests` (PlayerOption 2) on,
`Event_Recruit(self)` brought code `0x417` to
`ClientCommunicationSystem::HandleFailureEvent` (`0x172760`, the function both
WeenieError handlers forward to; listened there because the bridge already MinHooks
the handlers) about 8 ms later, on the render thread. With the option off the same
recruit brought no WeenieError (ACE's "already a member" chat line only).

The bridge (v130) baselines the WeenieError sequence its inventory hooks keep
(`AcBridge_ReadWeenieErrorSeq`) when a recruit or swear goes to the server, and a
refusing code after it (`AcBridge_SocialServerRefuses`, `social_channel.h`) ends the
operation REJECTED with `AC_SOCIAL_ERROR_SERVER_REFUSED` and the code in
`server_error`. Only the immediate refusals count, and only within a 2 s window
(`AC_BRIDGE_SOCIAL_REQUEST_SENT_MS`). After the window the operation ends SUCCEEDED as
sent, not reconciled, and the mailbox is free while the other player decides, as in
retail (#3339). Their later answer (declined, ignored, timed out) shows only in chat. A
refusal with no code also just ends as sent.

## XP share display

When Share XP is off the displayed percentage is zero. With even splitting it uses
`FellowshipSystem::GetEvenSplitXPPctg(member_count)`; otherwise it divides the
member's `GetExperienceProportion(level)` by the Fellowship-wide sum. Call these
client functions rather than carrying a duplicated table or formula.

| Fellows | Client fraction | Retail integer display |
|---:|---:|---:|
| 1 | 1.0 | 100 |
| 2 | 0.75 | 75 |
| 3 | 0.60 | 60 |
| 4 | 0.55 | 55 |
| 5 | 0.50 | 50 |
| 6 | 0.45 | 45 |
| 7 | 0.40 | 40 |
| 8 | 0.35 | 35 |
| 9 | 0.311111... | 31 |

The ninth-member value comes from the binary; it differs from the commonly copied
wiki value of 30%.

Probes: `re/tools/frida/world_map_fellowship_*.js`,
`social_fellowship_invite_*_probe.js`, `social_fellowship_vitals_request_probe.js`.
