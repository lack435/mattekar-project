# Retail keymap (factory defaults and the on-disk file)

Reference for keybind parity (#3698), the Classic preset (#3699) and keymap import
(#3700). RVAs are `acclient.exe` (no ASLR).

## Where the keymap comes from

- **Factory map:** a `CMasterInputMap` (DB type `0x1D`, DID range
  `0x14000000-0x1400FFFF`, extension `.keymap`) in `client_portal.dat`. At startup
  `CInputManager_WIN32_OnStartup` calls `AddKeyMap(1)` @ `0x687510`, which resolves it
  with `DBObj_GetByEnum(1, 10, 0x1d)` and merges it into the live map.
- **Player file:** `AddKeyMap(PString)` @ `0x687AE0` then parses the player's text
  keymap and merges it over the factory map (`CMasterInputMap_Merge`, permissive).
  `SaveKeyMap` @ `0x687C70` writes the live map back on client shutdown.
- **Location:** the keymap directory is the directory of `UserPreferences.ini`
  (`gmKeyboardUI_GetKeymapDirectory` @ `0x4DB540`, `UserPreferences_SetDefaultFile` @
  `0x437510`). That directory is `Documents\Asheron's Call\` (resolve Documents as a known
  folder: it is often redirected to OneDrive). The stack's client uses the same folder.
- **Active file:** `[Input] KeymapFile=acclient.keymap` in `UserPreferences.ini`, relative
  to that directory. If the named file does not exist, the client runs on the factory map
  and writes it to that name on shutdown.

## Recapturing the factory map

Captured 2026-10-30. Repeat this after a DAT change:

1. Close the client with `restart_client(confirm=true, relaunch=false)`, because it
   rewrites `UserPreferences.ini` on shutdown.
2. Back up `UserPreferences.ini` and set `KeymapFile=` to a name that does not exist.
3. `launch_client`, then close it gracefully the same way. The client writes the factory
   map to that name.
4. Restore `UserPreferences.ini` from the backup and delete the generated file.

The generated `.keymap` is not committed: its header is Turbine text. Only the table below
is kept.

The Bindings section is identical to the published Throne of Destiny file at
https://gitlab.com/Cyprias/SkunkTrader/-/raw/master/docs/acclient.keymap.txt. The only
difference between the two files is the `Devices` list, which enumerates the machine's
joysticks. `TogglePluginManager` (Ctrl+Shift+F1) is part of the factory map: it was
present on a launch without Decal.

## File format

Turbine PFileNode text, read by `CMasterInputMap_FromFileNode` @ `0x690F30`:

- `#` comment lines, then exactly four top nodes: the name with a GUID, `Devices`,
  `MetaKeys` and `Bindings`. A file with any other shape is rejected.
- `Devices [ Keyboard [ GUID_SysKeyboard ] Mouse [ GUID_SysMouse ] Virtual [ GUID_Virtual ]
  Joystick [ <guid> ] ... ]`: a binding's device field is an index into this list.
- `MetaKeys [ 1 [ 0 DIK_LSHIFT ] 2 [ 0 DIK_LCONTROL ] 2 [ 0 DIK_RCONTROL ] 3 [ 0 DIK_LMENU ]
  3 [ 0 DIK_RALT ] 4 [ 0 DIK_LWIN ] 4 [ 0 DIK_RWIN ] 5 [ 1 DIMOFS_BUTTON3 ]
  6 [ 1 DIMOFS_BUTTON4 ] ]`: metakey N is modifier mask bit `1 << (N-1)`. With the factory
  metakeys, `0x1` = Shift, `0x2` = Ctrl, `0x4` = Alt, `0x8` = Win, and `0x10` / `0x20` are
  mouse buttons 4 and 5 used as modifiers.
- `Bindings [ <Section> [ <Action> [ "" [ <device> <control> [AxisPositive|AxisNegative] ]
  [<hex mask>] [Analog|MouseDblClick] ] ... ] ... ]`. Sections are retail's input-map
  contexts (`CMasterInputMap_ReadBindingsFromFileNode` @ `0x6909E0`). An action can be listed more
  than once; each entry is another chord for it. Players unbind a key with the action
  `DoNothing`.
- Controls are DirectInput names: `DIK_*` for keys, `DIMOFS_*` for mouse
  (`DIMOFS_BUTTON0` left, `DIMOFS_BUTTON1` right, `DIMOFS_BUTTON2` middle, `DIMOFS_Z` the
  wheel). The name table is `ControlNameMapper_LoadSemantics` @ `0x68C770`.

## Factory bindings

Keyboard unless marked. Several chords for one action are separated by commas.

### MovementCommands

| Action | Keys |
|---|---|
| MovementJump | Space |
| MovementForward | W, Up |
| MovementBackup | X, Down |
| MovementTurnLeft | A, Left |
| MovementTurnRight | D, Right |
| MovementStrafeLeft | Z, Alt+A, Alt+Left |
| MovementStrafeRight | C, Alt+D, Alt+Right |
| MovementWalkMode | LeftShift (held) |
| MovementRunLock | Q |
| MovementStop | S |
| Ready | Y |
| Sitting | G |
| Crouch | H |
| Sleeping | B |

### ItemSelectionCommands

| Action | Keys |
|---|---|
| SelectionPickUp | F |
| SelectionSplitStack | T |
| SelectionPreviousSelection | P |
| SelectionClosestCompassItem | Backspace |
| SelectionPreviousCompassItem | `-` |
| SelectionNextCompassItem | `=` |
| SelectionClosestItem | `\` |
| SelectionPreviousItem | `[` |
| SelectionNextItem | `]` |
| SelectionClosestMonster | `'` |
| SelectionPreviousMonster | L |
| SelectionNextMonster | `;` |
| SelectionLastAttacker | Home |
| SelectionClosestPlayer | `/` |
| SelectionPreviousPlayer | `,` |
| SelectionNextPlayer | `.` |
| SelectionPreviousFellow | N |
| SelectionNextFellow | M |

### UICommands

| Action | Keys |
|---|---|
| SelectionExamine | E |
| USE | R |
| CaptureScreenshot | Numpad `*` |
| ToggleHelp | F1 |
| TogglePluginManager | Ctrl+Shift+F1 |
| ToggleAllegiancePanel | F3 |
| ToggleFellowshipPanel | F4 |
| ToggleSpellbookPanel | F5 |
| ToggleSpellComponentsPanel | F6 |
| ToggleAttributesPanel | F8 |
| ToggleSkillsPanel | F9 |
| ToggleWorldPanel | F10 |
| ToggleOptionsPanel | F11 |
| ToggleInventoryPanel | F12 |
| ToggleFloatingChatWindow1..4 | Alt+1..Alt+4 |
| EscapeKey | Escape |
| LOGOUT | Shift+Escape |

F2 and F7 have no UI binding (F2 is a camera key below).

### QuickslotCommands (the item shortcut bar)

| Action | Keys |
|---|---|
| UseQuickSlot_1..9 | 1..9, Ctrl+1..Ctrl+9 |
| UseQuickSlot_14..18 | Alt+5..Alt+9 |
| CreateShortcut | 0, Ctrl+0 |

`UseQuickSlot_N` is the 18-slot item shortcut bar ([item-shortcuts.md](item-shortcuts.md));
slots 10-13 have no factory key. The spell bar is `UseSpellSlot_N`, bound only in
MagicCombat. So outside magic mode 1..9 use item shortcuts, in magic mode they cast from
the spell bar, and Ctrl+1..9 always use item shortcuts.

### Chat

| Section | Action | Keys |
|---|---|---|
| ToggleChatEntry | ToggleChatEntry | Tab |
| ChatCommands | EnterChatMode | Enter |

### Combat sections

The same keys mean different things per combat mode:

| Section | Action | Keys |
|---|---|---|
| Combat | CombatToggleCombat | `` ` `` (grave) |
| MeleeCombat | CombatDecreaseAttackPower / CombatIncreaseAttackPower | Insert / PageUp |
| MeleeCombat | CombatLowAttack / CombatMediumAttack / CombatHighAttack | Delete / End / PageDown |
| MissileCombat | CombatDecreaseMissileAccuracy / CombatIncreaseMissileAccuracy | Insert / PageUp |
| MissileCombat | CombatAimLow / CombatAimMedium / CombatAimHigh | Delete / End / PageDown |
| MagicCombat | CombatPrevSpellTab / CombatNextSpellTab | Insert / PageUp |
| MagicCombat | CombatFirstSpellTab / CombatLastSpellTab | Ctrl+Insert / Ctrl+PageUp |
| MagicCombat | CombatPrevSpell / CombatCastCurrentSpell / CombatNextSpell | Delete / End / PageDown |
| MagicCombat | CombatFirstSpell / CombatLastSpell | Ctrl+Delete / Ctrl+PageDown |
| MagicCombat | UseSpellSlot_1..9 | 1..9 |

### Emotes

| Action | Keys |
|---|---|
| PointState | K |
| Laugh | I |
| Wave | J |
| Cheer | O |
| Cry | U |

### Camera

| Section | Action | Keys |
|---|---|---|
| CameraControls | CameraActivateAlternateMode | Numpad `/`, F2 |
| CameraControls | CameraInstantMouseLook | Mouse middle button (held) |
| CameraControls | CameraRotateLeft / Right / Up / Down | Numpad 4 / 6 / 8 / 2 |
| CameraControls | CameraMoveToward / CameraMoveAway | Numpad `-` / Numpad `+` |
| CameraControls | CameraViewDefault | Numpad 0 |
| CameraControls | CameraViewFirstPerson | Numpad `.` |
| CameraControls | CameraViewLookDown | Numpad 5 |
| CameraControls | CameraViewMapMode | Numpad Enter |
| CameraAlternateControls | CameraRotateLeft / Right / Up / Down | Left / Right / Up / Down |

The factory keymap binds CameraInstantMouseLook to the middle button. Stock also
turns the character and camera together on a right-button drag, as measured in
[the native camera wire notes](../wire/original-view-camera.md#mouse-look-and-wheel-response).
The arrow-key rotation is in the CameraAlternateControls context, entered with
F2 or Numpad `/`.

### Mouse and targeting

| Section | Action | Control |
|---|---|---|
| TargetedUsage | SelectLeft / SelectRight | Left / right button |
| MouseCommands | PointerX / PointerY | Mouse axes (Analog) |
| MouseCommands | SelectLeft / SelectRight / SelectMid | Left / right / middle button |
| MouseCommands | SelectDblLeft / SelectDblRight / SelectDblMid | Double-click of each button |
| ScrollableControls | ScrollUp / ScrollDown | Wheel up / down, Ctrl+Up / Ctrl+Down |

### Text, dialog and system keys

These sections cover text editing and window chrome that Mattekar's UI owns; they are
listed for completeness, not for porting.

| Section | Bindings |
|---|---|
| EditControls | Cursor movement on the arrows, PageUp/PageDown, Home/End (Ctrl for word and document); Escape; Enter = AcceptInput; Delete; Backspace |
| CopyAndPasteControls | Copy Ctrl+C, Ctrl+Insert; Cut Ctrl+X, Shift+Delete; Paste Ctrl+V, Shift+Insert |
| DialogBoxes | Escape; Enter = AcceptInput |
| SystemKeys | Alt+Enter, Alt+Tab, Alt+F4, Ctrl+Shift+Escape |

## Original View toggle and Sit

The factory map assigns plain G to Sit. The nearest surrounding keys F, H, T,
Y and B already have retail actions. Plain V, diagonally below G, has no action
in the factory capture. Its only entry in the linked text export is Ctrl+V for
PasteText. Original View reserves G and F7 for its view toggle and uses plain
V for Sit. Classic in Remastered keeps G for Sit and F7 for its view toggle.
