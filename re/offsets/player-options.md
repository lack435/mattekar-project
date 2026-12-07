# Player options

ADR 0021: the client's 53-entry `PlayerOption` snapshot (IDs 0-52) and its authoritative write
path (`bridge/src/player_options.cpp`).

## Client functions

2015 non-ASLR client build.

| Function | VA | RVA | Calling convention and signature |
|---|---:|---:|---|
| `PlayerModule::GetOption` | `0x005D4AF0` | `0x1D4AF0` | `bool __thiscall(PlayerModule*, uint32 option)` |
| `PlayerModule::SetOption` | `0x005D4F20` | `0x1D4F20` | `void __thiscall(PlayerModule*, uint32 option, bool value)` |
| `PlayerModule::GetDefaultOptionValue` | `0x005D3A30` | `0x1D3A30` | `bool __stdcall(uint32 option)` |
| `PlayerModule::CoordinatesOnRadar` | `0x005D40C0` | `0x1D40C0` | `bool __thiscall(PlayerModule*)` |
| `CM_Character::Event_PlayerOptionChangedEvent` | `0x006A2330` | `0x2A2330` | `bool __cdecl(uint32 option, int value)` |
| `CPlayerModule::SaveToServer` | `0x0059B670` | `0x19B670` | `void __thiscall(CPlayerModule*, bool force)`; `this` is `CPlayerSystem + 0x30` |

The `CPlayerSystem*` global is at RVA `0x47119C`. The `PlayerModule` base is
embedded at `CPlayerSystem + 0x34`; it is not a separately owned pointer. A
`PlayerOption` is an index from 0 through 52, never a character-option bitmask.
Index 20 is `CoordinatesOnRadar`.

**The default getter is `__stdcall`** (every return path ends with `ret 4`).
Treating it as cdecl advances ESP twice per call and corrupts the render-thread
stack.

## Write sequence

`PlayerModule::SetOption` changes the bit only when the value changes, then runs
the module's change callback (`0x59B8F0`). That callback runs every client side
effect an option has: `SmartBox::EnableWeather` (4), `LScape::SetDay` (5), the
distance-fog read (48), combat-target tracking (7), the IgnoreFellowship /
AutoAccept coupling (2, 18), and the UI notice whose listeners re-lay the side-by-side
vitals (19), set hold-run (10) and enable the chat talk focuses (35-38, 46).
Retail's Options page checkbox Apply calls the setter and nothing else per option.
How the change reaches the server depends on the option
(`re/wire/player-state-actions.md`, "Character options"):

- Immediate options (0, 1, 2, 15-18, 25, 27, 35-39, 42, 43, 46, 47, 49-52): the
  callback sends `Event_PlayerOptionChangedEvent` (0x0005) itself.
- Every other option: the setter only marks the module dirty. Retail's page save
  (`0x4F3370`) sends the whole module through `CPlayerModule::SaveToServer`
  (CharacterOptionsEvent 0x01A1). Logoff, or the in-world tick 480 s after the first
  dirty change, does the same.

The bridge does what the page does, on the client render thread:

1. Validate the current in-world identity and snapshot generation.
2. Call `PlayerModule::SetOption(option, value)`.
3. Read the option back through `GetOption`; stop if it does not match.
4. For an option that is not immediate, call `CPlayerModule::SaveToServer(false)`.
5. Reconcile only against a later coherent authoritative option snapshot.

Prohibited: a non-immediate option set without the module save, UI-notice-only writes (fanning out the UI notice
does not persist either), raw `PlayerModule` bitfield writes, guessed packets,
worker-thread calls, object-id-only identity, and success inferred from a
same-session read.

`re/tools/frida/player_options_roundtrip.js` is a destructive reproduction: it
snapshots all 52 current/default values, toggles option 20 at EndScene entry, and
restores it at EndScene return through the same sequence. It does not replace a
graceful-relog check of server persistence.

## Identity and generation boundary

The minimum coherent snapshot identity is:

- process-unique bridge epoch;
- non-zero in-world player object id;
- monotonically advancing option snapshot generation; and
- all 53 option values captured from one `PlayerModule` on the client render thread.

The player object id alone is not a session boundary: the same id survives a relog
while the `PlayerModule` address changes. A request carries the expected bridge
epoch, player id, snapshot generation, option index, and desired value. The bridge
rejects an unavailable player, an identity mismatch, a stale generation, an
out-of-range or non-allowlisted option, and any second request while one is
pending. Results carry submitted and observed identity/generation fields so UE can
distinguish rejection, dispatch, reconciliation, timeout, and bridge loss.

A hot bridge reload creates a new bridge epoch even if the client process and
player id are unchanged. A relog or character switch invalidates the snapshot
before any new write becomes eligible. UE never retains a client option as local
durable truth.
