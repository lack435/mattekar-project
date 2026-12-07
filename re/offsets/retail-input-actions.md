# Retail input actions (dispatching the client's own keymap actions)

How the bridge runs one of retail's keymap actions (SelectionNextMonster, MovementRunLock, USE, ...) with
retail's own semantics: protocol v154 `AcRetailActionTransport`, `bridge/src/retail_action.cpp` (#3698).
RVAs are `acclient.exe` (no ASLR). Everything here was verified live on 2026-10-30 with Frida probes against
an in-world client, then through the bridge from UE key presses.

## The dispatch a key press ends in

`CInputManager_WIN32::FireInputEvent` (`0x289890`) matches a key to an input action in the active input
maps, builds an `InputEvent` and calls `CInputManager::FireActionEvent`, which reaches

`CInputManager::SendActionToListeners` (RVA `0x31440`), `thiscall void(InputEvent*)`, `ret 4`. It calls
`event->m_pcCallback->OnAction(event)` (vtable slot 1) and, when that does not take the event and the
window has focus, every handler on `m_actionList`. Prologue:
`56 57 8B 7C 24 0C 8B F1 8B 4F 40 85 C9 74 0A 8B`.

The bridge builds the event itself and calls `SendActionToListeners` (through an ESP save/restore), so the
client's handler decides what the action does. Only the press is sent: retail binds these actions to the
key's press, and the handlers do not test `m_fStart` (a second event would run the action again).

- `CInputManager*` global: RVA `0x437FF4`.
- `CInputManager::m_inputMapList` (the registered input maps and their callbacks): the list at `+0x6C`,
  `_head` at `+0x70`. A node is `{map id, IInputActionCallback*, priority, next, prev}` (20 bytes).
- `InputEvent` (72 bytes): action `+0x00`, map id `+0x04`, key `+0x08` (`0xFFFFFFFF` for none), metamode
  `+0x0C`, activation `+0x10`, extent `+0x14` (1.0 on a press), timestamp `+0x18`, toggle type `+0x1C`,
  `m_fStart` `+0x20`, time began `+0x28` (double), repeats `+0x30`/`+0x34`, mouse `+0x38`, callback `+0x40`.
- The master input map (`CInputManager_WIN32::m_InputMap`, embedded) has its sections hash at
  `CInputManager + 0x2D8`; a section is a `CInputMap` `{parent, map id, HashList<QualifiedControl, action>}`.
  Dumping it against the factory keymap ([retail-keymap.md](retail-keymap.md)) gave the ids below.

## Registered maps and their handlers

| Map id | Keymap section | Callback (`OnAction`) |
|---|---|---|
| `0x4` | MovementCommands | `ACCmdInterp` (`0x58C1A0`) |
| `0x10000002` | Combat | `ClientCombatSystem` (`0x56E640`) |
| `0x10000006` | Emotes | `ACCmdInterp` (`0x58C1A0`) |
| `0x10000007` | ItemSelectionCommands | `CPlayerSystem` (`0x562600`) |
| `0x10000009` | UICommands | `ClientUISystem` (`0x565930`) |
| `0x1000000A` | ChatCommands | chat callback (`0x4F62F0`) |
| `0x1000000D` | ToggleChatEntry | chat callback (`0x4F62F0`) |

## Action ids

Input action ids are not the command ids of `string2command` (`0x09000112` NextMonster is the chat
command; the keymap action is `0x10000037`).

**ItemSelectionCommands** (`CPlayerSystem::OnAction` switches on `action - 0x1000002A`):

| Id | Action | Verified |
|---|---|---|
| `0x1000002C` | SelectionPickUp | live (a ground stack into the pack) |
| `0x1000002D` | SelectionSplitStack | live: no effect (it reads the hidden toolbar's split quantity) |
| `0x1000002E` | SelectionPreviousSelection | live |
| `0x1000002F` / `30` / `31` | Closest / Previous / Next CompassItem | |
| `0x10000032` / `33` / `34` | Closest / Previous / Next Item | |
| `0x10000035` / `36` / `37` | Closest / Previous / Next Monster | live (cycles and wraps) |
| `0x10000038` | SelectionLastAttacker | live |
| `0x10000039` / `3A` / `3B` | Closest / Previous / Next Player | |
| `0x1000003C` / `3D` | Previous / Next Fellow | |

**MovementCommands** (`ACCmdInterp::OnAction` switches on `action - 0x29` through the table at `0x58C30C`):
`0x29` forward, `0x2A` backup, `0x2B` MovementStop (`SetMotion(Ready, 1)`; live: ends autorun), `0x2C` /
`0x2D` strafe right / left, `0x2E` / `0x2F` turn right / left, `0x30` MovementRunLock (`SetMotion(0x090000C7
AutoRun, 1)`, a toggle; live: "AutoRun ON"/"AutoRun OFF", and a forward or back key ends it), `0x31` jump,
`0x32` walk mode (held). Postures are bound here too: `0x10000094` Ready, `0x10000095` Crouch, `0x10000096`
Sitting, `0x10000097` Sleeping (not yet run through the channel).

**UICommands**: `0x10000025` USE, `0x1000002B` SelectionExamine (live: appraises the selection), the panel
toggles F1-F12 (`0x7B`, `0x1000000E`-`0x1000001A`), floating chat Alt+1-4 (`0x10000114`-`0x10000117`).

**ToggleChatEntry**: `0x10000024`, on Tab in map `0x1000000D`.
The live binding's control is `0x000F0000` (DIK_TAB), modifier word zero,
activation 3. Dispatching a press at EndScene changes the active UI root at
`UIElementManager + 0x32C` from null to the chat root; another press returns
it to null. The main draft is retained. Floating-chat actions in UICommands
show windows 1 through 4 and a second press hides the corresponding window,
as the main chat's numbered buttons do. These transitions were checked on a
generated Yaraq character with the registered callbacks and verified dispatch
prologue; the local reference frames showed all four windows open then closed.

**Emotes**: `0x100000A2` Cheer, `0x100000A7` Cry, `0x100000B2` Laugh, `0x100000BE` PointState, `0x100000E5`
Wave (dispatched without error; the animation was not checked).
