# Input -- Native Client Input Handling

Scope: Input handlers, action callbacks, key/mouse processing structures and functions.

Source: `Chorizite.NativeClientBootstrapper/AcClient/Input.cs`

---

## Globals

| name | VA | RVA | type |
|---|---|---|---|
| `ICIDM::s_cidm` | 0x00837FF4 | 0x437FF4 | `ICIDM**` |
| `CInputManager_WIN32::sm_timeTap` | 0x008F8C6C | 0x4F8C6C | `UInt32*` |
| `CInputManager_WIN32::sm_cxDblClick` | 0x008F8C70 | 0x4F8C70 | `UInt32*` |
| `CInputManager_WIN32::sm_cyDblClick` | 0x008F8C74 | 0x4F8C74 | `UInt32*` |
| `CInputManager_WIN32::sm_timeDoubleClick` | 0x008F8C68 | 0x4F8C68 | `UInt32*` |
| `CInputManager::sm_timeKeyRepeatDelay` | 0x00818A78 | 0x418A78 | `Double*` (long double) |
| `CInputManager::sm_timeKeyRepeatSpeed` | 0x00818A80 | 0x418A80 | `Double*` (long double) |

---

## Enums

### ControlType
(used throughout; exact members not declared in this file -- usage implies at least keyboard/mouse/joystick discriminants)

### DeviceType
(field in `DeviceKeyMapEntry`, vtable slot in `ICIDM`; members not declared in this file)

### MouseLookBehavior
(parameter to `ConfigureMouseLookMode`; members not declared in this file)

### ActionStateChangeType
(return of `ActionState::AddKeyPress` / `RemoveKeyPress`; members not declared in this file)

### SubControlIndex
(return of `CInputManager_WIN32::SubControlFromData`; members not declared in this file)

### CallbackLoseFocusResult
(vtable return in `IInputActionCallback`; members not declared in this file)

---

## Struct: ICIDM

Abstract base / interface for the input manager. `CInputManager` (and through it `CInputManager_WIN32`) inherits from this.

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | C++ type | notes |
|---|---|---|---|---|
| 0 | `vfptr` | `ICIDM.Vtbl*` | `ICIDM::Vtbl*` | vtable pointer |

**Global singleton**: `ICIDM::s_cidm` @ VA 0x00837FF4 / RVA 0x437FF4 (`ICIDM**`).

### ICIDM::Vtbl (function pointers -- declared order)

| slot | name | C++ signature |
|---|---|---|
| 0 | `__vecDelDtor` | `void* (ICIDM*, unsigned int)` |
| 1-5 | *(gap 20 bytes / 5 slots)* | -- |
| 6 | `GetMouseX` | `int (ICIDM*)` |
| 7 | `GetMouseY` | `int (ICIDM*)` |
| 8 | `SetMouseXY` | `bool (ICIDM*, int, int)` |
| 9 | `ClearKeyMap` | `bool (ICIDM*)` |
| 10 | *(gap 4 bytes / 1 slot)* | -- |
| 11 | `AddKeyMap` | `bool (ICIDM*, PStringBase<char>)` |
| 12 | `SaveKeyMap` | `bool (ICIDM*, PStringBase<char>)` |
| 13 | `RegisterInputMap` | `bool (ICIDM*, unsigned int, IInputActionCallback*, int)` |
| 14 | `UnregisterInputMap` | `bool (ICIDM*, unsigned int, IInputActionCallback*)` |
| 15 | `UnregisterCallback` | `void (ICIDM*, IInputActionCallback*)` |
| 16 | `SetActionMap` | `bool (ICIDM*, unsigned int)` |
| 17 | `GetActionMap` | `ActionMap* (ICIDM*)` |
| 18 | `RegisterInputHandler` | `bool (ICIDM*, CInputHandler*, unsigned int)` |
| 19 | `UnregisterInputHandler` | `bool (ICIDM*, CInputHandler*, unsigned int)` |
| 20 | `IsMetaKey` | `bool (ICIDM*, ControlSpecification)` |
| 21 | `GetDeviceTypeFromKey` | `DeviceType (ICIDM*, ControlSpecification)` |
| 22 | `ShiftKeyDown` | `bool (ICIDM*)` |
| 23 | `CtrlKeyDown` | `bool (ICIDM*)` |
| 24 | `AltKeyDown` | `bool (ICIDM*)` |
| 25 | `SetMouseLookMode` | `void (ICIDM*, bool)` |
| 26 | `GetMouseLookMode` | `bool (ICIDM*)` |
| 27 | `ConfigureMouseLookMode` | `void (ICIDM*, MouseLookBehavior, int, int)` |
| 28 | `OnMessage` | `int (ICIDM*, tagMSG*, bool*)` |
| 29 | `Activate` | `void (ICIDM*, bool)` |
| 30 | `OnUIElementActivationChanging` | `void (ICIDM*)` |
| 31 | *(gap 4 bytes / 1 slot -- "maybe empty")* | -- |
| 32 | `GetNameFromKey` | `PStringBase<char>* (ICIDM*, PStringBase<char>*, ControlSpecification)` |
| 33 | `GetNameFromMetaKey` | `PStringBase<char>* (ICIDM*, PStringBase<char>*, ControlSpecification)` |
| 34 | `BindAction` | `bool (ICIDM*, QualifiedControl, unsigned int, unsigned int)` |
| 35 | `UnbindByKey` | `bool (ICIDM*, QualifiedControl, unsigned int)` |
| 36 | `FindKeysForAction` | `bool (ICIDM*, unsigned int, unsigned int, List<QualifiedControl>*)` |
| 37 | `FindConflictingInputMaps` | `bool (ICIDM*, unsigned int, List<unsigned long>*)` |
| 38 | `FindConflictingControls` | `bool (ICIDM*, QualifiedControl*, unsigned int, SmartArray<pair<QualifiedControl,unsigned long>>*)` |
| 39 | `UnbindAllByAction` | `bool (ICIDM*, unsigned int, unsigned int)` |
| 40 | `GetDoubleClickDelay` | `unsigned int (ICIDM*)` |
| 41 | `GetTapDelay` | `unsigned int (ICIDM*)` |
| 42 | `SetTextMode` | `void (ICIDM*, bool)` |
| 43 | `GetTextMode` | `bool (ICIDM*)` |

---

## Struct: CInputManager

Base input manager (sits inside `CInputManager_WIN32.a0`).

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | C++ type | notes |
|---|---|---|---|---|
| 0 | `a0` | `ICIDM` | `ICIDM` | vtable via ICIDM base |
| 1 | `m_ptMousePos` | `tagPOINT` | `tagPOINT` | current mouse position |
| 2 | `m_ttLastInputEvent` | `Double` | `long double` | 8-byte; timestamp of last input |
| 3 | `m_fWantMouseLookMode` | `Byte` | `bool` | |
| 4 | `m_fInMouseLookMode` | `Byte` | `bool` | |
| 5 | `m_textMode` | `Byte` | `bool` | text-input mode flag |
| 6 | `m_lastFocus` | `Byte` | `bool` | |
| 7 | `m_actionList` | `_List<PTR<CInputHandler>>` | `List<CInputHandler*>` | action event handlers |
| 8 | `m_characterList` | `_List<PTR<CInputHandler>>` | `List<CInputHandler*>` | character (WM_CHAR) handlers |
| 9 | `m_mouseLookList` | `_List<PTR<CInputHandler>>` | `List<CInputHandler*>` | mouse-look delta handlers |
| 10 | `m_mouseMoveList` | `_List<PTR<CInputHandler>>` | `List<CInputHandler*>` | mouse-position handlers |
| 11 | `m_focusSwitchList` | `_List<PTR<CInputHandler>>` | `List<CInputHandler*>` | focus-gained/lost handlers |
| 12 | `m_inputMapList` | `_List<CInputManager.InputMapEntry>` | `List<InputMapEntry>` | registered input maps |
| 13 | `m_pKeyHitHandler` | `CInputHandler*` | `CInputHandler*` | single key-hit handler |
| 14 | `m_MouseLookSensitivity` | `Single` | `float` | |
| 15 | `m_MouseLookSmoothingAmount` | `Single` | `float` | |
| 16 | `m_InvertMouseLookYAxis` | `Byte` | `bool` | |
| 17 | `m_UseMouseTurning` | `Byte` | `bool` | |
| 18 | `m_action_map` | `ActionMap*` | `ActionMap*` | |
| 19 | `m_hashActionStates` | `IntrusiveHashTable<UInt32, PTR<ActionState>>` | `IntrusiveHashTable<unsigned int, ActionState*>` | keyed by action ID |

### CInputManager::InputMapEntry

| # | field | C# type | C++ type |
|---|---|---|---|
| 0 | `m_mapID` | `UInt32` | `unsigned int` |
| 1 | `m_pcCallback` | `IInputActionCallback*` | `IInputActionCallback*` |
| 2 | `m_nPriority` | `int` | `int` |

### CInputManager functions

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| `__Ctor` | 0x00432430 | 0x032430 | thiscall | `void (CInputManager*)` |
| `ActivateActionKey` | 0x004327F0 | 0x0327F0 | thiscall | `void (CInputManager*, InputEvent*)` |
| `CallCharacterHandler` | 0x00431350 | 0x031350 | thiscall | `void (CInputManager*, wchar_t)` |
| `CallFocusSwitchHandler` | 0x004313F0 | 0x0313F0 | thiscall | `void (CInputManager*, bool)` |
| `CallKeyHitHandler` | 0x00430EA0 | 0x030EA0 | thiscall | `bool (CInputManager*, QualifiedControl*, unsigned int*)` |
| `CallMouseLookHandler` | 0x004313C0 | 0x0313C0 | thiscall | `void (CInputManager*, int, int)` |
| `CallMouseMoveHandler` | 0x00431390 | 0x031390 | thiscall | `void (CInputManager*, int, int)` |
| `DeactivateActionKey` | 0x004326D0 | 0x0326D0 | thiscall | `void (CInputManager*, InputEvent*)` |
| `FireActionEvent` | 0x004328C0 | 0x0328C0 | thiscall | `void (CInputManager*, InputEvent*)` |
| `GetActionMap` | 0x00431CF0 | 0x031CF0 | thiscall | `ActionMap* (CInputManager*)` |
| `GetLastInputTimestamp` | 0x00431D00 | 0x031D00 | thiscall | `long double (CInputManager*)` |
| `GetMouseLookMode` | 0x00431CD0 | 0x031CD0 | thiscall | `bool (CInputManager*)` |
| `GetMouseX` | 0x004F1B20 | 0x0F1B20 | thiscall | `int (CInputManager*)` (returns ShortCutManager* -- likely int in disguise) |
| `GetTextMode` | 0x00431CE0 | 0x031CE0 | thiscall | `bool (CInputManager*)` |
| `IsActionInProgress` | 0x00431AF0 | 0x031AF0 | thiscall | `bool (CInputManager*, unsigned int)` |
| `OnStartup` | 0x00430E00 | 0x030E00 | thiscall | `bool (CInputManager*, int)` |
| `OnSwitchMouseMode` | 0x00430E90 | 0x030E90 | thiscall | `void (CInputManager*, bool)` |
| `RegisterInputHandler` | 0x00432140 | 0x032140 | thiscall | `bool (CInputManager*, CInputHandler*, unsigned int)` |
| `RegisterInputMap` | 0x00431D10 | 0x031D10 | thiscall | `bool (CInputManager*, unsigned int, IInputActionCallback*, int)` |
| `RegisterPreferences` | 0x004319B0 | 0x0319B0 | thiscall | `void (CInputManager*)` |
| `SendActionToListeners` | 0x00431440 | 0x031440 | thiscall | `void (CInputManager*, InputEvent*)` |
| `SetActionMap` | 0x00430E50 | 0x030E50 | thiscall | `bool (CInputManager*, unsigned int)` |
| `SetMouseLookMode` | 0x00431560 | 0x031560 | thiscall | `void (CInputManager*, bool)` |
| `SetTextMode` | 0x00431590 | 0x031590 | thiscall | `void (CInputManager*, bool)` |
| `StartAction` | 0x00430EC0 | 0x030EC0 | thiscall | `void (CInputManager*, InputEvent*)` |
| `ToggleActionKey` | 0x00432620 | 0x032620 | thiscall | `void (CInputManager*, InputEvent*)` |
| `TurnOffRunLock` | 0x00432780 | 0x032780 | thiscall | `void (CInputManager*)` |
| `UnregisterCallback` | 0x004318B0 | 0x0318B0 | thiscall | `void (CInputManager*, IInputActionCallback*)` |
| `UnregisterInputHandler` | 0x00431770 | 0x031770 | thiscall | `bool (CInputManager*, CInputHandler*, unsigned int)` |
| `UnregisterInputMap` | 0x00431870 | 0x031870 | thiscall | `bool (CInputManager*, unsigned int, IInputActionCallback*)` |
| `UseTime` | 0x00431D60 | 0x031D60 | thiscall | `void (CInputManager*)` |

---

## Struct: CInputManager_WIN32

Concrete Win32 / DirectInput implementation. Inherits `CInputManager` as first field.

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | C++ type | notes |
|---|---|---|---|---|
| 0 | `a0` | `CInputManager` | `CInputManager` | base (contains ICIDM vtable) |
| 1 | `m_pfnDirectInputCreate` | fn ptr | `HRESULT (__stdcall*)(HINSTANCE__*, unsigned int, _GUID*, void**, IUnknown*)` | loaded from DInput DLL |
| 2 | `m_hDInputDLL` | `HINSTANCE__*` | `HINSTANCE__*` | |
| 3 | `m_pDI` | `IDirectInput8A*` | `IDirectInput8A*` | |
| 4 | `m_hwnd` | `HWND__*` | `HWND__*` | |
| 5 | `m_aDevices` | `SmartArray<InputDevice>` | `SmartArray<InputDevice,1>` | |
| 6 | `m_nKeyboardDevice` | `UInt32` | `unsigned int` | index into m_aDevices |
| 7 | `m_nMouseDevice` | `UInt32` | `unsigned int` | |
| 8 | `m_nVirtualDevice` | `UInt32` | `unsigned int` | |
| 9 | `m_hashControlToType` | `HashTable<ControlSpecification,ControlType>` | -- | |
| 10 | `m_hashActiveControls` | `HashTable<ControlSpecification,RecentControlState>` | -- | |
| 11 | `m_InputMap` | `CMasterInputMap` | `CMasterInputMap` | embedded (not pointer) |
| 12 | `m_metaKeyMode` | `UInt32` | `unsigned int` | |
| 13 | `m_ButtonHistory` | `PriorityHash<ControlSpecification,ButtonHistoryEntry>` | -- | |
| 14 | `m_ptMousePosBeforeMouseLookMode` | `tagPOINT` | `tagPOINT` | |
| 15 | `m_eMouseLookBehavior` | `MouseLookBehavior` | `MouseLookBehavior` | |
| 16 | `m_ptNonMousePointerMovement` | `tagPOINT` | `tagPOINT` | |
| 17 | `m_fClientIsActive` | `Byte` | `bool` | |
| 18 | `m_fMainWindowHasFocus` | `Byte` | `bool` | |
| 19 | `m_cSetCapture` | `int` | `int` | |
| 20 | `m_bProcessingKeyDown` | `Byte` | `bool` | |
| 21 | `m_bProcessingActionInResponseToKeyDown` | `Byte` | `bool` | |
| 22 | `m_bIgnoreNextChar` | `Byte` | `bool` | |

### CInputManager_WIN32::InputDevice

| # | field | C# type | C++ type |
|---|---|---|---|
| 0 | `pDev` | `IDirectInputDevice8A*` | `IDirectInputDevice8A*` |
| 1 | `guidInstance` | `_GUID` | `_GUID` (16 bytes) |
| 2 | `guidProduct` | `_GUID` | `_GUID` (16 bytes) |
| 3 | `iDeviceIndex` | `UInt32` | `unsigned int` |
| 4 | `nType` | `UInt32` | `unsigned int` |
| 5 | `bActive` | `Byte` | `bool` |

### CInputManager_WIN32::RecentControlState

| # | field | C# type | C++ type |
|---|---|---|---|
| 0 | `dwData` | `UInt32` | `unsigned int` |
| 1 | `type` | `ControlType` | `ControlType` |
| 2 | `mode` | `UInt32` | `unsigned int` |
| 3 | `activation` | `UInt32` | `unsigned int` |
| 4 | `idActionMatched` | `UInt32` | `unsigned int` |
| 5 | `idInputMapMatched` | `UInt32` | `unsigned int` |

### CInputManager_WIN32::ButtonHistoryEntry

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | C++ type |
|---|---|---|---|
| 0 | `a0` | `CTimestamp<UInt32>` | `CTimestamp<unsigned int>` |
| 1 | `ptMousePos` | `tagPOINT` | `tagPOINT` |

### CInputManager_WIN32 functions

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| `__Ctor` | 0x006895D0 | 0x2895D0 | thiscall | `void (CInputManager_WIN32*)` |
| `AcquireAll` | 0x00687550 | 0x287550 | thiscall | `void (CInputManager_WIN32*)` |
| `Activate` | 0x0068AB30 | 0x28AB30 | thiscall | `void (CInputManager_WIN32*, bool)` |
| `AddDevice` | 0x00688240 | 0x288240 | thiscall | `HRESULT (CInputManager_WIN32*, unsigned int, _GUID*, _GUID*)` |
| `AddDevicePointer` | 0x00688070 | 0x288070 | thiscall | `void (CInputManager_WIN32*, unsigned int, _GUID*, _GUID*, IDirectInputDevice8A*)` |
| `AddDeviceToInputMap` | 0x00687080 | 0x287080 | thiscall | `bool (CInputManager_WIN32*, InputDevice*)` |
| `AddKeyMap(actID)` | 0x00687510 | 0x287510 | thiscall | `bool (CInputManager_WIN32*, unsigned int)` |
| `AddKeyMap(filename)` | 0x00687AE0 | 0x287AE0 | thiscall | `bool (CInputManager_WIN32*, PStringBase<char>)` |
| `AltKeyDown` | 0x006876F0 | 0x2876F0 | thiscall | `bool (CInputManager_WIN32*)` |
| `BindAction` | 0x006873F0 | 0x2873F0 | thiscall | `bool (CInputManager_WIN32*, QualifiedControl, unsigned int, unsigned int)` |
| `ClearKeyMap` | 0x00687100 | 0x287100 | thiscall | `bool (CInputManager_WIN32*)` |
| `ConfigureMouseLookMode` | 0x006896C0 | 0x2896C0 | thiscall | `void (CInputManager_WIN32*, MouseLookBehavior, int, int)` |
| `CtrlKeyDown` | 0x006876E0 | 0x2876E0 | thiscall | `bool (CInputManager_WIN32*)` |
| `DIDataToActivationType` | 0x00687250 | 0x287250 | thiscall | `unsigned int (CInputManager_WIN32*, ControlType, unsigned int, float*)` |
| `DITypeToControlType` | 0x006871E0 | 0x2871E0 | thiscall | `ControlType (CInputManager_WIN32*, unsigned int)` |
| `EnumSuitableDevices` | 0x00688810 | 0x288810 | thiscall | `bool (CInputManager_WIN32*)` |
| `EnumSuitableDevicesCB` | 0x00688440 | 0x288440 | thiscall | `int (CInputManager_WIN32*, void*)` (stdcall cb wrapped) |
| `FindConflictingControls` | 0x00688C80 | 0x288C80 | thiscall | `bool (CInputManager_WIN32*, QualifiedControl*, unsigned int, SmartArray<pair<QC,uint>>*)` |
| `FindConflictingInputMaps` | 0x00687440 | 0x287440 | thiscall | `bool (CInputManager_WIN32*, unsigned int, List<unsigned long>*)` |
| `FindKeysForAction` | 0x00688C40 | 0x288C40 | thiscall | `bool (CInputManager_WIN32*, unsigned int, unsigned int, List<QualifiedControl>*)` |
| `FireInputEvent` | 0x00689890 | 0x289890 | thiscall | `bool (CInputManager_WIN32*, ControlSpecification, ControlType, unsigned int, unsigned int)` |
| `GenerateKeyboardEvent` | 0x0068A3D0 | 0x28A3D0 | thiscall | `void (CInputManager_WIN32*, tagMSG*)` |
| `GenerateMouseButtonEvent` | 0x0068A4D0 | 0x28A4D0 | thiscall | `void (CInputManager_WIN32*, int, bool, unsigned int)` |
| `GenerateMouseWheelEvent` | 0x0068A5A0 | 0x28A5A0 | thiscall | `void (CInputManager_WIN32*, int, unsigned int)` |
| `GetDeviceTypeFromKey` | 0x00687900 | 0x287900 | thiscall | `DeviceType (CInputManager_WIN32*, ControlSpecification)` |
| `GetDoubleClickDelay` | 0x006896F0 | 0x2896F0 | thiscall | `unsigned int (CInputManager_WIN32*)` |
| `GetInput` | 0x0068A830 | 0x28A830 | thiscall | `void (CInputManager_WIN32*)` -- polls DirectInput devices |
| `GetNameFromKey(QC)` | 0x00688F70 | 0x288F70 | thiscall | `PStringBase<char>* (CInputManager_WIN32*, PStringBase<char>*, QualifiedControl*)` |
| `GetNameFromKey(CS)` | 0x00688F30 | 0x288F30 | thiscall | `PStringBase<char>* (CInputManager_WIN32*, PStringBase<char>*, ControlSpecification)` |
| `GetNameFromKey_Internal` | 0x00688890 | 0x288890 | thiscall | `PStringBase<char>* (CInputManager_WIN32*, PStringBase<char>*, ControlSpecification, unsigned int)` |
| `GetNameFromMetaKey` | 0x00688F50 | 0x288F50 | thiscall | `PStringBase<char>* (CInputManager_WIN32*, PStringBase<char>*, ControlSpecification)` |
| `GetPreviousControlState` | 0x00688470 | 0x288470 | thiscall | `bool (CInputManager_WIN32*, ControlSpecification, ControlType, RecentControlState*)` |
| `GetTapDelay` | 0x00689700 | 0x289700 | thiscall | `unsigned int (CInputManager_WIN32*)` |
| `InitializeKeymap` | 0x00687060 | 0x287060 | thiscall | `bool (CInputManager_WIN32*)` |
| `IsMetaKey` | 0x00687110 | 0x287110 | thiscall | `bool (CInputManager_WIN32*, ControlSpecification)` |
| `IsMetaKeyDown` | 0x00687660 | 0x287660 | thiscall | `bool (CInputManager_WIN32*, unsigned int)` |
| `OnMessage` | 0x0068ABC0 | 0x28ABC0 | thiscall | `int (CInputManager_WIN32*, tagMSG*, bool*)` -- Win32 message pump entry |
| `OnShutdown` | 0x006893B0 | 0x2893B0 | thiscall | `void (CInputManager_WIN32*)` |
| `OnStartup` | 0x00688DA0 | 0x288DA0 | thiscall | `bool (CInputManager_WIN32*, int)` |
| `OnSwitchMouseMode` | 0x0068A2A0 | 0x28A2A0 | thiscall | `void (CInputManager_WIN32*, bool)` |
| `OnSwitchTextMode` | 0x00687700 | 0x287700 | thiscall | `void (CInputManager_WIN32*, bool)` |
| `PollDevice` | 0x00687130 | 0x287130 | thiscall | `bool (CInputManager_WIN32*, IDirectInputDevice8A*, bool)` |
| `ProcessDeviceData` | 0x0068A070 | 0x28A070 | thiscall | `bool (CInputManager_WIN32*, unsigned int, DIDEVICEOBJECTDATA*)` |
| `ReleaseDevices` | 0x00687610 | 0x287610 | thiscall | `void (CInputManager_WIN32*)` |
| `ReleasePressedKeys` | 0x0068A620 | 0x28A620 | thiscall | `void (CInputManager_WIN32*)` |
| `SaveKeyMap` | 0x00687C70 | 0x287C70 | thiscall | `bool (CInputManager_WIN32*, PStringBase<char>)` |
| `SendActionToListeners` | 0x00687460 | 0x287460 | thiscall | `void (CInputManager_WIN32*, InputEvent*)` |
| `SetMouseXY` | 0x00689710 | 0x289710 | thiscall | `bool (CInputManager_WIN32*, int, int)` |
| `ShiftKeyDown` | 0x006876D0 | 0x2876D0 | thiscall | `bool (CInputManager_WIN32*)` |
| `SubControlFromData` | 0x00687320 | 0x287320 | thiscall | `SubControlIndex (CInputManager_WIN32*, ControlType, unsigned int)` |
| `SyncCursorToMousePos` | 0x006873B0 | 0x2873B0 | thiscall | `void (CInputManager_WIN32*)` |
| `UnacquireAll` | 0x006875C0 | 0x2875C0 | thiscall | `void (CInputManager_WIN32*)` |
| `UnbindAllByAction` | 0x00688CD0 | 0x288CD0 | thiscall | `bool (CInputManager_WIN32*, unsigned int, unsigned int)` |
| `UnbindByKey` | 0x00688BE0 | 0x288BE0 | thiscall | `bool (CInputManager_WIN32*, QualifiedControl, unsigned int)` |
| `UpdateCharacter` | 0x006871A0 | 0x2871A0 | thiscall | `void (CInputManager_WIN32*, wchar_t)` |
| `UseTime` | 0x0068ABB0 | 0x28ABB0 | thiscall | `void (CInputManager_WIN32*)` |

---

## Struct: CInputHandler

Pure virtual handler interface. Registered via `CInputManager::RegisterInputHandler` with a modes bitmask.

| # | field | C# type | C++ type |
|---|---|---|---|
| 0 | `vfptr` | `CInputHandler.Vtbl*` | `CInputHandler::Vtbl*` |

### CInputHandler::Vtbl

| slot | name | C++ signature |
|---|---|---|
| 0 | `ActionHandler` | `void (CInputHandler*, InputEvent*)` |
| 1 | `MouseMoveHandler` | `void (CInputHandler*, int, int)` |
| 2 | `MouseLookHandler` | `void (CInputHandler*, int, int)` |
| 3 | `FocusSwitchHandler` | `void (CInputHandler*, bool, int)` |
| 4 | `CharacterHandler` | `void (CInputHandler*, wchar_t)` |
| 5 | `KeyHitHandler` | `bool (CInputHandler*, QualifiedControl*, unsigned int*)` |

---

## Struct: IInputActionCallback

Per-map action callback interface. Registered with `RegisterInputMap`.

| # | field | C# type | C++ type |
|---|---|---|---|
| 0 | `vfptr` | `IInputActionCallback.Vtbl*` | `IInputActionCallback::Vtbl*` |

### IInputActionCallback::Vtbl

| slot | name | C++ signature |
|---|---|---|
| 0 | `__vecDelDtor` | `void* (IInputActionCallback*, unsigned int)` |
| 1 | `OnAction` | `bool (IInputActionCallback*, InputEvent*)` |
| 2 | `OnLoseFocus` | `CallbackLoseFocusResult (IInputActionCallback*, unsigned int, unsigned int, unsigned int)` |

### IInputActionCallback functions

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| `OnLoseFocus` | 0x006B4CF0 | 0x2B4CF0 | thiscall | `CallbackLoseFocusResult (IInputActionCallback*, unsigned int, unsigned int, unsigned int)` |

---

## Struct: InputEvent

Filled for every dispatched action. Passed to `IInputActionCallback::OnAction` and `CInputHandler::ActionHandler`.

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | C++ type | notes |
|---|---|---|---|---|
| 0 | `m_InputAction` | `UInt32` | `unsigned int` | action enum value |
| 1 | `m_InputMapID` | `UInt32` | `unsigned int` | which input map fired |
| 2 | `m_InputKey` | `QualifiedControl` | `QualifiedControl` | key + metamode + activation |
| 3 | `m_InputExtent` | `Single` | `float` | analog extent (0..1 for digital) |
| 4 | `m_InputTimestamp` | `UInt32` | `unsigned int` | DInput timestamp |
| 5 | `m_ToggleType` | `UInt32` | `unsigned int` | |
| 6 | `m_fStart` | `Byte` | `bool` | true = key-down / action start |
| 7 | `m_timeActionBegan` | `Double` | `long double` | 8-byte |
| 8 | `m_cRepeatDelta` | `UInt32` | `unsigned int` | new repeats this tick |
| 9 | `m_cRepeatTotal` | `UInt32` | `unsigned int` | total repeat count |
| 10 | `m_ptMousePos` | `tagPOINT` | `tagPOINT` | mouse coords at event time |
| 11 | `m_pcCallback` | `IInputActionCallback*` | `IInputActionCallback*` | owning callback |

### InputEvent functions

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| `__Ctor()` | 0x00430EE0 | 0x030EE0 | thiscall | `void (InputEvent*)` |
| `__Ctor(ActionState*)` | 0x00430FF0 | 0x030FF0 | thiscall | `void (InputEvent*, ActionState*)` |

---

## Struct: ActionState

Tracks live in-progress action. Stored in `CInputManager::m_hashActionStates`.

(Fields are commented-out in source; included for completeness.)

| # | field | C# type | C++ type | notes |
|---|---|---|---|---|
| 0 | `a0` | `IntrusiveHashData<UInt32, PTR<ActionState>>` | -- | hash-list linkage |
| 1 | `m_timeActionBegan` | `Double` | `long double` | 8-byte |
| 2 | `m_cRepeatCount` | `UInt32` | `unsigned int` | |
| 3 | `m_toggle` | `UInt32` | `unsigned int` | |
| 4 | `m_pcCallback` | `IInputActionCallback*` | `IInputActionCallback*` | |
| 5 | `m_rgKeys` | `SmartArray<SingleKeyInfo>` | `SmartArray<SingleKeyInfo,1>` | all keys currently holding action |

### ActionState::SingleKeyInfo

| # | field | C# type | C++ type |
|---|---|---|---|
| 0 | `key` | `ControlSpecification` | `ControlSpecification` |
| 1 | `extent` | `Single` | `float` |

### ActionState functions

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| `AddKeyPress` | 0x00431FA0 | 0x031FA0 | thiscall | `ActionStateChangeType (ActionState*, InputEvent*)` |
| `GetExtent` | 0x00430F90 | 0x030F90 | thiscall | `float (ActionState*)` |
| `RemoveKeyPress` | 0x004315C0 | 0x0315C0 | thiscall | `ActionStateChangeType (ActionState*, InputEvent*)` |

---

## Struct: QualifiedControl

A key binding with metamode and activation type.

| # | field | C# type | C++ type | notes |
|---|---|---|---|---|
| 0 | `m_key` | `ControlSpecification` | `ControlSpecification` | device + key id |
| 1 | `m_metamode` | `UInt32` | `unsigned int` | modifier meta-key mask |
| 2 | `m_activation` | `UInt32` | `unsigned int` | activation type (press/release/etc.) |

### QualifiedControl functions

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| `IsBetterMatch` | 0x0068B300 | 0x28B300 | thiscall | `bool (QualifiedControl*, QualifiedControl*, QualifiedControl*)` |
| `IsConflicting` | 0x0068B190 | 0x28B190 | thiscall | `bool (QualifiedControl*, QualifiedControl*)` |
| `IsExactlyEqual` | 0x0068B160 | 0x28B160 | thiscall | `bool (QualifiedControl*, QualifiedControl*)` |
| `Serialize` | 0x006855E0 | 0x2855E0 | thiscall | `void (QualifiedControl*, Archive*)` |
| `operator==` | (unverified) | -- | thiscall | `bool (QualifiedControl*, QualifiedControl*)` -- candidates: .text:0068A1D0 |

---

## Struct: ControlSpecification

Raw device+key identifier (2 x UInt32).

| # | field | C# type | C++ type | notes |
|---|---|---|---|---|
| 0 | `m_dwKey` | `UInt32` | `unsigned int` | DInput key code / object offset |
| 1 | `m_ofsKey` | `UInt32` | `unsigned int` | union: `m_idxDevice` or `m_eSubControl` |

### ControlSpecification functions

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| `operator%` | 0x00686FE0 | 0x286FE0 | thiscall | `unsigned int (ControlSpecification*, unsigned int nBuckets)` -- hash |
| `GetDIKName` | 0x0068BCB0 | 0x28BCB0 | thiscall | `PStringBase<char>* (ControlSpecification*, PStringBase<char>*)` |
| `Serialize` | 0x0068B220 | 0x28B220 | thiscall | `void (ControlSpecification*, Archive*)` |
| `FromFileNode` | (unverified) | -- | thiscall | `bool (ControlSpecification*, PFileNode*)` -- candidates: .text:0068B2B0 |
| `ToFileNode` | (unverified) | -- | thiscall | `bool (ControlSpecification*, PFileNode*, DeviceType)` -- candidates: .text:0068AB80 |

---

## Struct: ActionMap

Loaded from DAT; maps action IDs to input maps. Inherits `DBObj`.

| # | field | C# type | C++ type |
|---|---|---|---|
| 0 | `a0` | `DBObj` | `DBObj` |
| 1 | `m_hashInputMaps` | `HashList<UInt32, HashList<UInt32, ActionMapValue>>` | -- |
| 2 | `m_didStringTable` | `UInt32` | `IDClass<_tagDataID,32,0>` |
| 3 | `m_hashConflictingMaps` | `HashTable<UInt32, InputMapConflictsValue>` | -- |

### ActionMap functions (verified only)

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| `GetConflictingInputMaps` | 0x00685F30 | 0x285F30 | thiscall | `bool (ActionMap*, unsigned int, List<unsigned long>*)` |

---

## Struct: ActionMapValue

| # | field | C# type | C++ type |
|---|---|---|---|
| 0 | `m_eToggleType` | `UInt32` | `unsigned int` |
| 1 | `m_userBindingData` | `UserBindingValue` | `UserBindingValue` |

## Struct: UserBindingValue

| # | field | C# type | C++ type |
|---|---|---|---|
| 0 | `m_eActionClass` | `UInt32` | `unsigned int` |
| 1 | `m_action_name` | `UInt32` | `unsigned int` (string table DID) |
| 2 | `m_description` | `UInt32` | `unsigned int` (string table DID) |

## Struct: InputMapConflictsValue

| # | field | C# type | C++ type |
|---|---|---|---|
| 0 | `m_eInputMap` | `UInt32` | `unsigned int` |
| 1 | `m_listConflictingInputMaps` | `_List<UInt32>` | `List<unsigned long>` |

---

## Struct: CMasterInputMap

Top-level key binding map (contains per-section `CInputMap`s). Inherits `DBObj`.

| # | field | C# type | C++ type | notes |
|---|---|---|---|---|
| 0 | `a0` | `DBObj` | `DBObj` | |
| 1 | `m_strName` | `PStringBase<char>` | `PStringBase<char>` | |
| 2 | `m_guidMap` | `Turbine_GUID` | `Turbine_GUID` | |
| 3 | `m_rgDevices` | `SmartArray<DeviceKeyMapEntry>` | `SmartArray<DeviceKeyMapEntry,1>` | |
| 4 | `m_listMetaKeys` | `HashList<ControlSpecification,UInt32>` | -- | |
| 5 | `m_hashSections` | `HashList<UInt32, PTR<CInputMap>>` | -- | keyed by input-map ID |
| 6 | `m_dwUsedMetaKeys` | `UInt32` | `unsigned int` | bitmask |

### CMasterInputMap functions

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| `__Ctor` | 0x0068F710 | 0x28F710 | thiscall | `void (CMasterInputMap*)` |
| `AddDeviceEntry` | 0x0068E0A0 | 0x28E0A0 | thiscall | `int (CMasterInputMap*, DeviceKeyMapEntry*)` |
| `Clear` | 0x0068FA90 | 0x28FA90 | thiscall | `void (CMasterInputMap*)` |
| `CreateInputMap` | 0x00690260 | 0x290260 | thiscall | `CInputMap* (CMasterInputMap*, unsigned int)` |
| `FromFileNode` | 0x00690F30 | 0x290F30 | thiscall | `bool (CMasterInputMap*, PFileNode*)` |
| `GetInputMapByID` | 0x006887D0 | 0x2887D0 | thiscall | `CInputMap* (CMasterInputMap*, unsigned int)` |
| `IsMetaKey` | 0x0068E760 | 0x28E760 | thiscall | `bool (CMasterInputMap*, ControlSpecification)` |
| `KeyFromMetaMode` | 0x0068E7E0 | 0x28E7E0 | thiscall | `ControlSpecification* (CMasterInputMap*, ControlSpecification*, unsigned int)` |
| `Merge` | 0x00690640 | 0x290640 | thiscall | `bool (CMasterInputMap*, CMasterInputMap*, bool)` |
| `MetaModeFromKey` | 0x0068E7A0 | 0x28E7A0 | thiscall | `unsigned int (CMasterInputMap*, ControlSpecification)` |
| `ToFileNode` | 0x0068E850 | 0x28E850 | thiscall | `bool (CMasterInputMap*, PFileNode*)` |

---

## Struct: DeviceKeyMapEntry

| # | field | C# type | C++ type |
|---|---|---|---|
| 0 | `dt` | `DeviceType` | `DeviceType` |
| 1 | `guid` | `Turbine_GUID` | `Turbine_GUID` |

---

## Struct: CInputMap

One section (input-map ID) of the master binding table.

| # | field | C# type | C++ type |
|---|---|---|---|
| 0 | `m_pParent` | `CMasterInputMap*` | `CMasterInputMap*` |
| 1 | `m_eInputMapID` | `UInt32` | `unsigned int` |
| 2 | `m_listMappings` | `CInputMap.ActionBindingList` | `ActionBindingList` (wraps `HashList<QualifiedControl,UInt32>`) |

### CInputMap functions

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| `AddMapping` | 0x0068FEE0 | 0x28FEE0 | thiscall | `bool (CInputMap*, unsigned int, QualifiedControl)` |
| `FindBestMatch` | 0x0068E540 | 0x28E540 | thiscall | `bool (CInputMap*, QualifiedControl*, unsigned int*, QualifiedControl*)` |
| `FindConflictingControls` | 0x0068E550 | 0x28E550 | thiscall | `bool (CInputMap*, QualifiedControl*, SmartArray<pair<QC,uint>>*)` |
| `FindKeysForAction` | 0x0068E560 | 0x28E560 | thiscall | `bool (CInputMap*, unsigned int, List<QualifiedControl>*)` |
| `UnbindAllByAction` | 0x0068F950 | 0x28F950 | thiscall | `bool (CInputMap*, unsigned int)` |
| `UnbindByKey` | 0x0068F6B0 | 0x28F6B0 | thiscall | `bool (CInputMap*, QualifiedControl)` |

---

## Struct: tagMSG (Win32)

| # | field | C# type | C++ type |
|---|---|---|---|
| 0 | `hwnd` | `HWND__*` | `HWND__*` |
| 1 | `message` | `UInt32` | `unsigned int` |
| 2 | `wParam` | `UInt32` | `unsigned int` |
| 3 | `lParam` | `int` | `int` |
| 4 | `time` | `UInt32` | `unsigned int` |
| 5 | `pt` | `tagPOINT` | `tagPOINT` |

## Struct: DIDEVICEOBJECTDATA (DirectInput)

| # | field | C# type | C++ type |
|---|---|---|---|
| 0 | `dwOfs` | `UInt32` | `unsigned int` |
| 1 | `dwData` | `UInt32` | `unsigned int` |
| 2 | `dwTimeStamp` | `UInt32` | `unsigned int` |
| 3 | `dwSequence` | `UInt32` | `unsigned int` |
| 4 | `uAppData` | `UInt32` | `unsigned int` |

## Struct: IUnknown (COM)

| # | field | C# type | C++ type |
|---|---|---|---|
| 0 | `vfptr` | `IUnknown.Vtbl*` | `IUnknown::Vtbl*` |

### IUnknown::Vtbl

| slot | name | C++ signature |
|---|---|---|
| 0 | `QueryInterface` | `int (IUnknown*, _GUID*, void**)` stdcall |
| 1 | `AddRef` | `unsigned int (IUnknown*)` stdcall |
| 2 | `Release` | `unsigned int (IUnknown*)` stdcall |

---

## Notes / Gotchas

- **Input write-back path**: `CInputManager_WIN32::GenerateKeyboardEvent` (VA 0x0068A3D0), `GenerateMouseButtonEvent` (VA 0x0068A4D0), `GenerateMouseWheelEvent` (VA 0x0068A5A0) are the three synthesised-event entry points. Calling these directly from the bridge would inject input without needing PostMessage. They take a `tagMSG*` / raw values, not Win32 messages. The CLAUDE.md long-term goal mentions calling AC's camera handlers directly -- these three functions are the synthesised-input equivalents.
- **Singleton access**: `ICIDM::s_cidm` @ RVA 0x437FF4 is a pointer-to-pointer; dereference twice to reach the `CInputManager_WIN32` vtable. The actual concrete type is `CInputManager_WIN32` (inherits `CInputManager` which inherits `ICIDM`).
- **`GetMouseX` anomaly**: `CInputManager::GetMouseX` is bound to VA 0x004F1B20 but its C# return type is `ShortCutManager*` and the Chorizite source comment says `PlayerModule *this`. This looks like a copy-paste error in the Chorizite source; the RVA is in a different range (0x0F1B20) from the rest of `CInputManager`. Treat with suspicion.
- **ICIDM vtable gaps**: slots 1-5 (20 bytes) and slot 10 (4 bytes) and slot 31 (4 bytes, annotated "maybe empty") are gaps/unknowns -- do not assign slot numbers to named entries without accounting for them.
- **`IInputActionCallback::OnLoseFocus`**: the Chorizite source comment says `RenderDevice *this` for the C++ class. The C# binding is on `IInputActionCallback` -- likely a mis-attribution upstream. Signature looks valid but double-check if calling.
- **ActionState fields are commented-out** in source (surrounded by `/* */`) -- they are RE'd but Chorizite chose not to expose them. The function addresses for `AddKeyPress`/`RemoveKeyPress`/`GetExtent` are verified.
- **Mouse mode control**: `OnSwitchMouseMode` (CInputManager 0x00430E90, WIN32 0x0068A2A0) and `SetMouseLookMode` (0x00431560) are the clean API to toggle mouselook. `ConfigureMouseLookMode` also takes an x/y centre-point. These are relevant to the UE5 camera takeover plan.
