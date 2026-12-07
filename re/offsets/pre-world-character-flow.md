# Pre-world character flow

2015 retail `acclient.exe` (fixed image base `0x400000`). The native character
roster, enter-world handshake, character generation, and soft-delete used by ADR
0020 (`bridge/src/preworld_capture.cpp`, `preworld_creation.cpp`). The client stays
authoritative: call client-owned functions and copy client-owned data; never retain
pointers, synthesize protocol packets, or write UI widget fields. Every call runs on
the EndScene main-thread pump behind an exact UI-mode/vtable gate.

Candidate names and layouts came from [`ui.md`](../chorizite/ui.md),
[`player-client.md`](../chorizite/player-client.md), and
[`chargen.md`](../chorizite/chargen.md) (addresses from
[`symbols/entrypoints.tsv`](../chorizite/symbols/entrypoints.tsv)). The UI-flow RVAs
are `0x079xxx`; parts of the secondary prose tables mistranscribe them as
`0x379xxx`.

The passive observer is [`preworld_probe.js`](../tools/frida/preworld_probe.js)
(`run_frida_probe` with `script_name="preworld_probe.js", collect_seconds=30`, the
tool's maximum window). It calls no client functions; its snapshots run from Frida
hook/timer contexts and are not a production capture model.

## UI flow and persistent roster

`UIFlow::m_instance` is the pointer at RVA `0x43E72C`:

| Offset | Field |
|---|---|
| `+0x8c` | current UI mode |
| `+0x90` | queued UI mode |
| `+0x94` | current `UIMainFramework*` |
| `+0x98` | `UIPersistantData*` |

| Mode | Meaning |
|---|---|
| `0x10000008` | gameplay |
| `0x1000000a` | character management |
| `0x1000000b` | character generation |

| Function | RVA | Convention |
|---|---|---|
| `UIFlow::QueueUIMode` | `0x0797c0` | thiscall |
| `UIFlow::UseNewMode` | `0x079aa0` | thiscall |
| `UIPersistantData::RecvNotice_CharacterSet` | `0x079d00` | thiscall |
| `ECM_Character::SendNotice_CharacterSet` | `0x293aa0` | unproved; first stack arg observed |
| `CharacterSet::GetName(index)` | `0x0fe980` | `const char* __thiscall(CharacterSet*, int)` |
| `CharacterSet::GetGID(index)` | `0x0fe9b0` | `uint32_t __thiscall(CharacterSet*, int)` |
| `CharacterSet::GetSlot(gid)` | `0x0fe9e0` | `int __thiscall(CharacterSet*, uint32_t)` |

`UIPersistantData` is `0x50` bytes: embedded `CharacterSet` at `+0x04`,
received-set flag at `+0x48`, selected avatar GID at `+0x4c`. `CharacterSet`:

| Offset | Field |
|---|---|
| `+0x0c` | active `SmartArray<CharacterIdentity>` |
| `+0x18` | deleted `SmartArray<CharacterIdentity>` |
| `+0x24` | set status |
| `+0x28` | number of characters allowed |

- Each smart array is `(data pointer, m_sizeAndDeallocate, count)`. The packed
  `m_sizeAndDeallocate` mask is unproved: bound traversal by the count and a hard
  limit, never by that word.
- Identities are **`0x10`-byte inline records** in this build (not pointer elements
  as the secondary `ui.md` says): GID at `+0x04`, `PString` name at `+0x08`,
  soft-delete countdown at `+0x0c`.
- The accessors return byte-identical names to the inline copies, including a
  leading `+` whose meaning (display encoding, privilege marker, or server name) is
  unproved. Preserve both fields raw and fail closed on any mismatch; never strip
  the prefix. Deleted identities keep only the copied raw name (the accessors cover
  only the active array).
- One delete can produce several character-set notices with intermediate views. A
  notice pointer is borrowed: deep-copy each, validate the complete bounded
  snapshot, and publish one coherent generation.

## Host startup boundary

The host and developer launcher wait for character-management mode
(`0x1000000A`), its exact framework vtable (RVA `0x3C3FB0`), and the persistent
received-set byte at `+0x48` before injecting the bridge. The game HWND already
exists during login. An empty received roster is sufficient for the native
roster boundary. The
[transport handshake](../wire/transport.md#provisional-acknowledgments-during-login)
can stall at "Connected!" before any bridge injection.

For the DataPatchUI splash (mode `0x10000003`), the client's "Connected!" state uses the
current server recipient ID. It is a `uint16_t` at `ClientNet + 0x8A6E`, with the
`ClientNet*` at RVA `0x446F18`. For a valid ID in `1..255`, the receiver is at
`ClientNet + 0x20 + id * 0x88` (`0x545362..0x545375`). The receiver's leading
`uint16_t` must match the ID. State 4 at receiver `+0x48` sends and retries the
cookie response (`0x546882`, `0x546038`). The receive sequence at `+0x04`
starts at 1 (`0x549a8d` with the initial argument from `0x54678e`).
The developer launcher can observe this before loading any hooks. If the receiver
stays in state 4 with sequence 1 for 15 seconds, it requests one fresh login.
Sequenced transport progress ends the silence wait even if DAT negotiation is
still in progress.

## Select and enter world

The selected GID is also mirrored at `gmCharacterManagementUI + 0xb8`; that object's
vtable RVA is `0x3c3fb0`. Re-read the UI mode and current framework immediately
before dispatch and require character-management mode and that exact vtable.

| Function | RVA | Convention |
|---|---|---|
| `gmCharacterManagementUI::SelectCharacter` | `0x0ecdf0` | thiscall `(ui, gid)` |
| `gmCharacterManagementUI::EnterGame` | `0x0ee0d0` | thiscall `(ui)` |
| `CPlayerSystem::LogOnCharacter` | `0x160600` | thiscall |
| `Proto_UI::SendEnterWorldRequest` | `0x1475c0` | static/cdecl |
| `Proto_UI::SendEnterWorld` | `0x147780` | static/cdecl |
| `CM_Login::SendNotice_BeginEnterWorld` | `0x2ae770` | unproved |
| `gmCharacterManagementUI::RecvNotice_BeginEnterWorld` | `0x0e8680` | thiscall |

`SelectCharacter(gid)` updates both the management UI and the persistent selected
GID. `EnterGame` then runs: `LogOnCharacter(gid)` -> `SendEnterWorldRequest()` -> a
second `LogOnCharacter(gid)` after readiness -> `SendEnterWorld(gid)` ->
`SendNotice_BeginEnterWorld` -> UI mode `0x10000008` with the requested player
object in world. No window coordinate or mouse message is involved. (A Frida timer
thread can make these calls succeed, but that does not make arbitrary-thread
dispatch safe.)

Shutdown uses no character-management call: resolve the current-process `Turbine
Device Class` window, show it when hosted, and post `WM_CLOSE`. The creator's
normal Exit button instead opens a confirmation; a live stock Yes returned to
the character roster without closing the connection. Do not use a raw
`gmCharGenMainUI::DoExit` call as process shutdown.

## Character generation

Queueing UI mode `0x1000000b` creates the native generation UI, obtains the
client-owned `CharGenState`, randomizes it, and enters progress state 1.
`CPlayerSystem::GetCharGenState` (RVA `0x15e1e0`) reads the state pointer from
`CPlayerSystem + 0x2c` before a possibly allocating path; read the field directly.

| Function | RVA | Convention |
|---|---|---|
| `gmCharGenMainUI::Create` | `0x0e9070` | static/cdecl |
| `gmCharGenMainUI` constructor | `0x0e8b40` | thiscall |
| `gmCharGenMainUI::SetProgressState` | `0x0e86a0` | thiscall `(ui, state)` |
| `gmCharGenMainUI::DoExit` | `0x0e92e0` | thiscall (creator Exit confirmation; use the normal UI) |
| `gmCharGenMainUI::DoFinish` | `0x0e9e00` | thiscall `int(ui, bool)` |
| `gmCharGenMainUI::ListenToElementMessage` | `0x0ea0e0` | thiscall `(ui, msg*)` |
| `gmCharGenMainUI::RecvNotice_CharGenVerificationResponse` | `0x0e9cc0` | thiscall `(ui, response)` |
| `gmCGSummaryPage::ListenToElementMessage` | `0x07c300` | thiscall `(page, msg*)` |
| `gmCGAppearancePage::InitializePage` | `0x080180` | stores its `gmCG3DView` at page `+0x668` |
| `UIElement_Text::SetText` | `0x06a740` | thiscall `(text, PString*)` |
| `UIFramework::QueueUIMode` | `0x2a1740` | cdecl `(mode)`; returns from generation to management |
| `PStringBase<unsigned short>` ctor / dtor | `0x002730` / `0x0011b0` | thiscall |
| `CharGenState::RandomizeCharacter` | `0x1c7d60` | thiscall `(state, uint8)` |
| `CharGenState::SetName` | `0x1c4cf0` | thiscall `(state, const char*)` |
| `CharGenState::SetVerificationState` | `0x1c4780` | thiscall |
| `Proto_UI::SendCharGenResult` | `0x147630` | static/cdecl |
| `CPlayerSystem::Handle_CharGenVerificationResponse` | `0x15f620` | thiscall |
| `CM_CharGen::SendNotice_CharGenVerificationResponse` | `0x2b0610` | unproved |

Editing entry points the bridge also calls (constants and typedefs in
`preworld_capture_internal.h` / `preworld_creation.cpp`): skin/hair shade `0x1c4830` /
`0x1c4860`, skill level `0x1c4c00`, start area `0x1c4fe0`, the six primary
attributes `0x1c5640`-`0x1c58c0` (stride `0x80`), template `0x1c6a40`, fit template
`0x1c7110`, gender `0x1c7480`, heritage `0x1c7780`, skill trained/specialized cost
`0x1c36b0` / `0x1c37b0`; appearance-page category/choice/shade/listener `0x07e610` /
`0x07e100` / `0x07cc10` / `0x07f2e0`, `GetElementById` `0x063c00`, and creation view
update `0x0ef660`. Vtables: [character-generation.md](character-generation.md).

`CharGenState` fields:

| Offset | Field |
|---|---|
| `+0x1a0` | remaining primary-attribute credits |
| `+0x1b4` | remaining skill credits |
| `+0x1d0` | name buffer, 33 bytes |
| `+0x220` | verification state |
| `+0x224` | create-as-admin flag |

### The name and submit seam

- Put the name through the native text control (`UIElement_Text::SetText`), then run
  `gmCGSummaryPage::ListenToElementMessage` for element `0x10000402`, messages `0x12`
  and `0x44`: it sets the name-entered state, reads the text through the native UI,
  enforces the 32-character limit, and calls `CharGenState::SetName`.
- Finish is `gmCharGenMainUI::ListenToElementMessage` for element `0x100003c8`,
  message 1, with the summary page active; it calls `DoFinish(true)`, which trims
  the name, rejects an empty or unentered name, enforces the primary-credit warning,
  requires an undefined verification state, sets it pending, and calls
  `Proto_UI::SendCharGenResult`.
- Do not set the summary page's internal completion flag directly and call
  `DoFinish`: that is a widget-field write. Never send a handcrafted message.
- Verification response 1 = accepted: the client auto-enters the created character
  through the normal two-phase sequence. Response 3 (name in use) stays on the
  generation screen and resets verification to undefined; the same notice can
  arrive twice, so collapse duplicates into one immutable result.
- **The accepted name is the returned identity, not the request** (e.g.
  `PtwoGateLarch` -> `Ptwogatelarch`, with a `+` prefix in the roster); publish the
  returned name and GID.
- Unused skill credits are accepted by the server; remaining primary-attribute
  credits require an explicit confirmation before submit.
- Cancel: queue character-management mode through the native wrapper
  (`UIFramework::QueueUIMode`); reopening generation resets the state (empty name,
  undefined verification, name-entered false).
- Preview: the appearance page's `gmCG3DView` (`+0x668`) owns the live generation
  `CPhysicsObj` at `+0x08`; follow the same `CPhysicsObj -> CPartArray -> CSetup`
  composition as the world bridge (setup `0x0200004e`, 34 parts). If that chain is
  invalid, do not substitute a static portrait.
- Probes: [`preworld_p2_submit_gate.js`](../tools/frida/preworld_p2_submit_gate.js),
  [`preworld_p2_cancel_gate.js`](../tools/frida/preworld_p2_cancel_gate.js),
  [`preworld_p2_catalog_probe.js`](../tools/frida/preworld_p2_catalog_probe.js). Run
  them without the bridge injected (one main-thread hook owner), and use a
  wall-clock deadline, not a frame count (the hidden client renders very fast).

## Delete and restore

| Function | RVA | Convention |
|---|---|---|
| `CPlayerSystem::DeleteCharacter` | `0x1605a0` | thiscall `(ps, gid)` |
| `Proto_UI::SendDeleteCharacter` | `0x1476f0` | static/cdecl |
| `CPlayerSystem::Handle_CharacterDelete` | `0x15e310` | thiscall |
| `CPlayerSystem::RestoreCharacter` | `0x15e480` | thiscall |
| `Proto_UI::SendAdminRestoreCharacter` | `0x1478b0` | static/cdecl |

Delete is a soft-delete: the identity stays in the active array with a nonzero
`greyedSeconds`, and the retail UI disables enter/delete and offers restore. The
bridge requires typed-name confirmation, fresh roster generation checks, and
authoritative result reconciliation.

**Restore is NO-GO.** Calling `RestoreCharacter(playerSystem, gid)` on a greyed
identity reached `SendAdminRestoreCharacter` but left an incoherent in-session
roster (the target listed both greyed and ungreyed, another character missing),
although a fresh launch later showed a coherent roster. The exact argument contract
is unproved; the lead is the native `RestoreCharacterButton` path through
`gmCharacterManagementUI::ListenToElementMessage`, which must be hooked and compared
before any use.
