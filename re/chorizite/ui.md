# AC Client -- Keystone/Legacy UI System

Scope: UIElementId enum, UIRegion/UIElement hierarchy, UIFlow singleton, UIMainFramework,
supporting structs (UISurface, MediaMachine, StateDesc, NoticeHandler, GlobalEventHandler,
gmDataPatchUI, gmSmartBoxUI, etc.).  Relevant to future native-UE-UI phase.

Source: `Chorizite.NativeClientBootstrapper/AcClient/UIElementId.cs`,
`.../UIRegion.cs`, `.../UIFlow.cs`, `.../GMDataPatchUI.cs`

---

## UIElementId enum

`public enum UIElementId : uint` -- ~700+ members, IDs span **0x10000001 - 0x100006E5**.

### Representative sample by group

**Fonts**
```
basefont12=0x10000370  basefont14=0x10000371  basefont16=0x10000372
basefont18=0x10000373  basefont22=0x10000374  basefont24=0x10000375
sansfont12=0x10000376  sansfont14=0x10000377  sansfont16=0x10000378
sansfont18=0x10000379  sansfont22=0x1000037A  sansfont24=0x1000037B
fancyfont24=0x10000382 fancyfont30=0x10000383 fancyfont36=0x10000384
fancyfont38=0x10000385 fancyfont40=0x10000386 fancyfont46=0x10000387
fancyfont48=0x10000388
```

**Early / internal IDs**
```
PreprocField=0x10000001  StageName=0x10000002  StatusBar=0x10000003
Toolbar=0x10000004  PauseButton=0x10000005  PlayButton=0x10000006
FrameAdvanceButton=0x10000007  SkipToNextButton=0x10000008
SkipToEndButton=0x10000009  StatusField=0x1000000A  StatusText=0x1000000B
RootChat_Field=0x1000000E  ChatLogField=0x10000010  ChatLog=0x10000011
ChatEntryField=0x10000013  ChatPanelTextEntry=0x10000016
```

**Character management / char-select**
```
WorldName=0x1000039B  CharacterListBox=0x1000039D  RestoreCharacterButton=0x1000039E
DeleteCharacterButton=0x1000039F  CreateCharacterButton=0x100003A0
EnterGameButton=0x100003A2  CharacterSlotTemplate=0x100003A5
```

**Character creation pages**
```
RootCharGenMaster=0x100003CC  CGBackground=0x100003CD  CGProgressBar=0x100003CE
CGHeritagePage=0x100003D1  CGProfessionPage=0x100003D2  CGSkillsPage=0x100003D3
CGAppearancePage=0x100003D4  CGTownPage=0x100003D5  CGSummaryPage=0x100003D6
HeritageField=0x100003BD  AluvianRadio=0x100003BF  RadioGhu=0x100003C1
RadioSho=0x100003C2  RadioViamont=0x100003C3  RadioGearKnight=0x100005A9
RadioShadow=0x10000590  RadioPenumbraen=0x10000591  RadioUndead=0x100005BF
RadioEmpyrean=0x100005C4  RadioOlthoi=0x100005C7  RadioOlthoiAcid=0x100005C8
RadioAunTumerok=0x100005E8  RadioAunLugian=0x100005F0  RadioLugian=0x100005F1
```

**Gameplay root containers**
```
RootGameplay_Field=0x10000495
RootGameplay_StatusBar_Field=0x10000496
RootGameplay_Panel_Field=0x10000497
RootGameplay_Chat_Field=0x10000498
RootGameplay_EnvPanel_Field=0x10000499
RootGameplay_SmartBox_Field=0x1000049A
RootGameplay_Keyboard_Field=0x100004A8
RootGameplay_Admin_Field=0x100004D1
RootGameplay_FloatyChat1_Field=0x10000505 (2,3,4 follow)
RootGameplay_FloatyExamination_Field=0x100005F7
RootGameplay_FloatyVitals_Field=0x100005FA
RootGameplay_FloatyEnvPanel_Field=0x100005FD
RootGameplay_FloatyPanel_Field=0x100005FF
RootGameplay_FloatyMainChat_Field=0x10000601
RootGameplay_FloatyToolbar_Field=0x10000603
RootGameplay_OptionsMenu_Field=0x10000604
RootGameplay_PowerBar_Field=0x10000613
RootGameplay_FloatyIndicators_Field=0x10000611
```

**Patch/connect screen (gmDataPatchUI fields)**
```
PatchField=0x1000041A  ConnectProgress=0x1000041E  PatchProgress=0x1000041F
ConnectText=0x10000420  PatchText=0x10000421  Meter_Patch=0x10000422
```

**SmartBox / radar / combat**
```
RootSmartBox_Field=0x10000037  Radar=0x1000003D  RadarCoords=0x1000003E
RadarImage=0x1000003F  RadarNorth=0x10000040
RootCombat_Field=0x1000004B  PowerSlider=0x1000004F  PowerMeter=0x10000050
HighAttack=0x10000057  MediumAttack=0x10000058  LowAttack=0x10000059
VividTargetIndicator_Selected=0x10000038
VividTargetIndicator_Offscreen=0x10000045
```

**Item slots (equipment)**
```
ItemSlot_Equip_WeaponReady=0x1000044B  ItemSlot_Equip_ShieldReady=0x1000044D
ItemSlot_Equip_Head=0x100005B4  ItemSlot_Equip_Chest=0x100005B5
ItemSlot_Equip_Cloak=0x100005EA  ItemSlot_Equip_TrinketOne=0x1000058F
ItemSlot_Equip_SigilOne=0x10000592  ItemSlot_Equip_SigilTwo=0x10000593
ItemSlot_Equip_SigilThree=0x10000594
```

**Shortcut bar**
```
ItemSlot_Shortcut_01=0x1000043B ... ItemSlot_Shortcut_09=0x10000443
```

**Social / titles / allegiance / quests**
```
RootFriends_Field=0x10000511  FriendsListBox=0x10000517
RootCharacterTitle_Field=0x1000052D  RootSquelch_Field=0x1000053C
RootContracts_Field=0x100005CD  ContractName=0x100005D1  ContractStatus=0x100005D2
RootJournal_Field=0x1000055B  QuestManagementPanel_Field=0x10000559
AllegianceNameText=0x1000053A
```

**Barber shop**
```
BarberField=0x10000598  RootBarber_Field=0x10000599
BarberViewportBox=0x1000059A  Barber3DViewport=0x1000059B
BarberHairSpin=0x1000059E  BarberApplyButton=0x100005A6  BarberCancelButton=0x100005A7
```

**Options menu**
```
OptionsMenu=0x10000606  CharacterInformationButton=0x10000607
ConfigureKeyboardButton=0x10000609  LeaveWorldButton=0x1000060D
QuitButton=0x1000060E  LockUI=0x10000619
```

**Floaty windows (vitals, env, examination, indicators, power bar)**
```
RootFloatyVitals_Field=0x100005F9  RootFloatyEnvPanel_Field=0x100005FB
RootFloatyExamination_Field=0x100005F2  RootFloatyIndicators_Field=0x10000610
RootFloatyPowerBar_Field=0x10000612  RootFloatyMainChat_Field=0x10000600
RootFloatyToolbar_Field=0x10000602  RootFloatStatus_Field=0x100005E4
```

Full set: ~700 members.  Use `GetChildRecursive(id)` on a root `UIElement*` to look up by id at runtime.

---

## UIMode enum (UIFlow._curMode / _nextMode)

Not enumerated in these files; value is `UInt32`.  Key transitions driven by `UIFlow::QueueUIMode`.

---

## Globals

| name | VA | RVA | type |
|---|---|---|---|
| `UIFlow::m_instance` | 0x0083E72C | 0x43E72C | `UIFlow**` |
| `ClientUISystem::s_pUISystem` | 0x00871354 | 0x471354 | `ClientUISystem**` |
| `Proto_UI::eventCounter_` | 0x00846F38 | 0x446F38 | `UInt32*` |
| `Proto_UI::m_UnorderedStamp` | 0x00846F3C | 0x446F3C | `UInt16*` |
| `GlobalEventHandler::geh` | 0x00838374 | 0x438374 | `GlobalEventHandler*` (dereferenced pointer -- the global holds the pointer) |

---

## UIFlow

Bases: `Interface`, `NoticeHandler`, `UIListener`, `Turbine_RefCount`

### Fields

| # | field | C# type | notes |
|---|---|---|---|
| 1 | a0 | Interface | |
| 2 | a1 | NoticeHandler | |
| 3 | a2 | UIListener | |
| 4 | m_cTurbineRefCount | Turbine_RefCount | |
| 5 | _curMode | UIMode (UInt32) | current UI mode |
| 6 | _nextMode | UIMode (UInt32) | queued UI mode |
| 7 | _curUI | UIMainFramework* | active framework |
| 8 | _data | UIPersistantData* | char-select persistent data |
| 9 | _nextText | StringInfo | error text for next mode |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

### Function table

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| `__Ctor` | 0x004799C0 | 0x3799C0 | thiscall | `void UIFlow::UIFlow()` |
| `AddRef` | 0x00479940 | 0x379940 | thiscall | `uint UIFlow::AddRef()` |
| `Release` | 0x00479950 | 0x379950 | thiscall | `uint UIFlow::Release()` |
| `GetPersistantData` | 0x0051DFB0 | 0x11DFB0 | thiscall | `UIPersistantData* UIFlow::GetPersistantData()` |
| `QueueUIMode` | 0x004797C0 | 0x3797C0 | thiscall | `void UIFlow::QueueUIMode(uint newMode)` |
| `QueueUIModeWithError` | 0x004797F0 | 0x3797F0 | thiscall | `void UIFlow::QueueUIModeWithError(uint newMode, StringInfo* newText)` |
| `UseNewMode` | 0x00479AA0 | 0x379AA0 | thiscall | `void UIFlow::UseNewMode()` |
| `Update` | 0x00479830 | 0x379830 | thiscall | `void UIFlow::Update()` |
| `ListenToGlobalMessage` | 0x00479BA0 | 0x379BA0 | thiscall | `void UIFlow::ListenToGlobalMessage(uint messageID, int data_int)` |
| `QueryInterface` | 0x004798E0 | 0x3798E0 | thiscall | `TResult* UIFlow::QueryInterface(TResult*, Turbine_GUID*, void**)` |
| `RegisterFrameworkClass` (static) | 0x00479C50 | 0x379C50 | cdecl | `void UIFlow::RegisterFrameworkClass(uint mode, UIMainFramework*(__cdecl*)())` |
| `_frameworkCreateMethodTable` (global) | (unverified) | -- | -- | `HashTable<UInt32,UIMainFramework*(__cdecl*)()>*` |

---

## UIMainFramework

Bases: `UIFramework`

### Fields

| # | field | C# type | notes |
|---|---|---|---|
| 1 | a0 | UIFramework | |
| 2 | m_rootElements | SmartArray\<PTR\<UIElement\>\> | list of root UIElements |

### Function table

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| `__Ctor` | 0x006A1AB0 | 0x2A1AB0 | thiscall | `void UIMainFramework::UIMainFramework()` |
| `CreateAndAddRootElement` | 0x006A1A20 | 0x2A1A20 | thiscall | `UIElement* CreateAndAddRootElement(uint layoutEnum, uint elementID)` |
| `CreateAndAddRootElementByDataID` | 0x006A1B70 | 0x2A1B70 | thiscall | `UIElement* CreateAndAddRootElementByDataID(uint layoutID, uint elementID)` |
| `RemoveRootElement` | 0x006A1A60 | 0x2A1A60 | thiscall | `void RemoveRootElement(UIElement** element)` |

---

## UIFramework

Bases: `UIListener`

### Fields

| # | field | C# type | notes |
|---|---|---|---|
| 1 | a0 | UIListener | |
| 2 | m_bCanForceHide | Byte | bool |
| 3 | m_bIsForcedHidden | Byte | bool |
| 4 | m_shown | Byte | bool |
| 5 | m_children | SmartArray\<int\> | UIChildFramework* list |

### Function table

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| `__Ctor` | 0x006A1900 | 0x2A1900 | thiscall | `void UIFramework::UIFramework()` |
| `AddChild` | 0x006A19C0 | 0x2A19C0 | thiscall | `void AddChild(UIChildFramework*)` |
| `RemoveChild` | 0x006A18B0 | 0x2A18B0 | thiscall | `void RemoveChild(UIChildFramework*)` |
| `FindChild` | 0x006A1830 | 0x2A1830 | thiscall | `int FindChild(UIChildFramework*)` |
| `ForceHidden` | 0x006A17C0 | 0x2A17C0 | thiscall | `void ForceHidden(bool hide)` |
| `Show` | 0x006A1750 | 0x2A1750 | thiscall | `void Show(bool shown)` |
| `Shown` | 0x004E7AE0 | 0x0E7AE0 | thiscall | `bool Shown()` |
| `GetPersistantData` | 0x006A1730 | 0x2A1730 | thiscall | `UIPersistantData* GetPersistantData()` |
| `QueueUIMode` | 0x006A1740 | 0x2A1740 | thiscall | `void QueueUIMode(uint newMode)` |
| `ListenToElementMessage` | 0x006A1860 | 0x2A1860 | thiscall | `UIElementMessageListenResult ListenToElementMessage(UIElementMessageInfo*)` |

---

## UIChildFramework

Bases: `UIFramework`

| # | field | C# type | notes |
|---|---|---|---|
| 1 | a0 | UIFramework | |
| 2 | m_parent | UIFramework* | |

---

## UIPersistantData

Bases: `NoticeHandler`

| # | field | C# type | notes |
|---|---|---|---|
| 1 | a0 | NoticeHandler | |
| 2 | _charSet | CharacterSet | character list received from server |
| 3 | _receivedSet | Byte | bool -- set received flag |
| 4 | m_iidSelectedAvatar | UInt32 | GID of selected character |

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| `__Ctor` | 0x00479E00 | 0x379E00 | thiscall | `void UIPersistantData::UIPersistantData()` |
| `RecvNotice_CharacterSet` | 0x00479D00 | 0x379D00 | thiscall | `void RecvNotice_CharacterSet(CharacterSet*)` |

---

## CharacterSet

Bases: `PackObj`, `StrHashData`

| # | field | C# type | notes |
|---|---|---|---|
| 1 | a0 | PackObj | |
| 2 | a1 | StrHashData | |
| 3 | set_ | SmartArray\<PTR\<CharacterIdentity\>\> | active characters |
| 4 | delSet_ | SmartArray\<PTR\<CharacterIdentity\>\> | deleted characters |
| 5 | status_ | UInt32 | |
| 6 | numAllowedCharacters_ | Int32 | |
| 7 | account_ | accountID | |
| 8 | m_fUseTurbineChat | Int32 | bool |
| 9 | m_fHasThroneofDestiny | Int32 | bool |

Key functions (VA / RVA): `__Ctor`=0x00479D30/0x379D30, `AddIdentity`=0x004FEF70/0x0FEF70, `ClearIdentity`=0x004FE960/0x0FE960, `GetGID`=0x004FE9B0/0x0FE9B0, `GetName`=0x004FE980/0x0FE980, `GetSlot`=0x004FE9E0/0x0FE9E0, `GetIdentity`=0x004E8B20/0x0E8B20, `UnPack`=0x004FEDC0/0x0FEDC0.
UNVERIFIED: `operator=`, `Pack`, `pack_size`.

---

## CharacterIdentity

Bases: `PackObj`

| # | field | C# type | notes |
|---|---|---|---|
| 1 | a0 | PackObj | |
| 2 | gid_ | UInt32 | object GID |
| 3 | name_ | PStringBase\<char\> | character name |
| 4 | secondsGreyedOut_ | UInt32 | 0 = can enter |

`__Ctor`=0x004FF180/0x0FF180, `UnPack`=0x004FF300/0x0FF300.
UNVERIFIED: `operator=`, `Pack`, `pack_size`.

---

## accountID

| # | field | C# type | notes |
|---|---|---|---|
| 1 | name | PStringBase\<Char\> | |
| 2 | fIsDarkMajestyExpansion_ | Int32 | bool |
| 3 | m_fIsThroneOfDestinyExpansion | Int32 | bool |
| 4 | m_fPreOrderedThroneOfDestinyExpansion | Int32 | bool |

`__Ctor`=0x004E9280/0x0E9280.

---

## UIQueueManager

Bases: `IQueuedUIEventDeliverer`, `Turbine_RefCount`

Contains system pointers: `m_pUISystem`, `m_pObjMaintSystem`, `m_pMagicSystem`, `m_pCommunicationSystem`, `m_pAllegianceSystem`, `m_pFellowshipSystem`, `m_pPlayerSystem`, `m_pHousingSystem`, `m_pMiniGameSystem`, `m_pAdminSystem`, `m_pCombatSystem`, `m_pTradeSystem`.

| function | VA | RVA | conv |
|---|---|---|---|
| `__Ctor` | 0x0055B530 | 0x15B530 | thiscall |
| `OnStartup` | 0x0055B820 | 0x15B820 | thiscall |
| `OnShutdown` | 0x0055B340 | 0x15B340 | thiscall |
| `Release` | 0x0055B7F0 | 0x15B7F0 | thiscall |
| `UseTime` | 0x0055E050 | 0x15E050 | thiscall |

UNVERIFIED: `CrucialOrderedEventsReceived`, `HandleOrderingForBlob`, `HandleStringUpdateEvents`, `OnBeginCharacterSession`, `OnEndCharacterSession`, `ProcessEphemeralNetBlob`, `ProcessNetBlobData`, `ProcessOrderedNetBlob`, `QueryInterface`.

---

## ClientUISystem

Bases: `ClientSystem`, `IInputActionCallback`, `Turbine_RefCount`

### Fields

| # | field | C# type | notes |
|---|---|---|---|
| 1 | a0 | ClientSystem | |
| 2 | a1 | IInputActionCallback | |
| 3 | m_cTurbineRefCount | Turbine_RefCount | |
| 4 | m_cBusy | UInt32 | busy counter |
| 5 | groundObject | UInt32 | IID |
| 6 | requestedGroundObject | UInt32 | IID |
| 7 | vendorID | UInt32 | IID |
| 8 | attemptOpenVendorID | UInt32 | IID |
| 9 | attemptSaleObjectID | UInt32 | IID |
| 10 | targetMode | Target_Mode | enum |
| 11 | m_didCurrentCursor | UInt32 | DID |
| 12 | soundTable | CSoundTable* | |
| 13 | m_bLeaveTargetMode | Byte | bool |
| 14 | m_pCameraSet | CameraSet* | **camera bridge integration point** |
| 15 | m_bRadarVisible | Byte | bool |
| 16 | m_bRadarBlank | Byte | bool |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

### Function table

| function | VA | RVA | conv | notes |
|---|---|---|---|---|
| `GetUISystem` (static) | 0x00564D30 | 0x164D30 | cdecl | returns `ClientUISystem*` singleton |
| `__Ctor` | 0x00565540 | 0x165540 | thiscall | |
| `InitializeCameraSet` | 0x00564F60 | 0x164F60 | thiscall | `(SmartBox*)` -- **bridge relevance** |
| `AccessCameraSet` | 0x00564F90 | 0x164F90 | thiscall | returns `CameraSet*` |
| `OnStartup` | 0x00564D40 | 0x164D40 | thiscall | |
| `OnShutdown` | 0x00565170 | 0x165170 | thiscall | |
| `OnBeginCharacterSession` | 0x00565380 | 0x165380 | thiscall | |
| `OnEndCharacterSession` | 0x00565870 | 0x165870 | thiscall | |
| `UseTime` | 0x00565F90 | 0x165F90 | thiscall | |
| `ExamineObject` | 0x005657B0 | 0x1657B0 | thiscall | `(uint i_iid)` |
| `UseObject` | 0x00565750 | 0x165750 | thiscall | `(uint i_iid)` |
| `SetGroundObject` | 0x005652B0 | 0x1652B0 | thiscall | `(uint, bool)` |
| `SetTargetMode` | 0x005656E0 | 0x1656E0 | thiscall | `(Target_Mode)` |
| `CleanUpGameUI` | 0x00565640 | 0x165640 | thiscall | |
| `CloseVendor` | 0x00564E10 | 0x164E10 | thiscall | `(bool _updating)` |
| `Handle_VendorInfo` | 0x00566AB0 | 0x166AB0 | thiscall | `(void* buff, uint size)` |
| `Handle_Login__WorldInfo` | 0x00564F40 | 0x164F40 | thiscall | `(int, int, PStringBase<char>*)` |
| `Handle_Misc__PortalStormBrewing` | 0x00565D70 | 0x165D70 | thiscall | `(float)` |
| `Handle_Misc__PortalStormImminent` | 0x00565E40 | 0x165E40 | thiscall | `(float)` |
| `Handle_Misc__PortalStormSubsided` | 0x00565CD0 | 0x165CD0 | thiscall | |
| `Handle_Character__ConfirmationDone` | 0x00564F20 | 0x164F20 | thiscall | `(int, uint)` |
| `Handle_Character__ConfirmationRequest` | 0x00564E40 | 0x164E40 | thiscall | `(int, uint, PStringBase<char>*)` |
| `Handle_Character__StartBarber` | 0x00565050 | 0x165050 | thiscall | 16 DID/int params |
| `Handle_Social__AddOrSetCharacterTitle` | 0x00565000 | 0x165000 | thiscall | `(uint, int)` |
| `Handle_Social__CharacterTitleTable` | 0x00564FE0 | 0x164FE0 | thiscall | |
| `Handle_Social__FriendsUpdate` | 0x00564FC0 | 0x164FC0 | thiscall | |
| `Handle_Social__SendClientContractTracker` | 0x005654F0 | 0x1654F0 | thiscall | |
| `Handle_Social__SendClientContractTrackerTable` | 0x00565030 | 0x165030 | thiscall | |
| `Handle_Inventory__Recv_SalvageOperationsResultData` | 0x005663C0 | 0x1663C0 | thiscall | |
| `Handle_Item__UseDone` | 0x005656A0 | 0x1656A0 | thiscall | `(uint etype)` |
| `Handle_Item__QueryItemManaResponse` | 0x00564D80 | 0x164D80 | thiscall | `(uint, float, int)` |
| `OnViewContents` | 0x00566610 | 0x166610 | thiscall | `(uint obj, PackableList<ContentProfile>*)` |
| `OnAction` | 0x00565930 | 0x165930 | thiscall | `(InputEvent*)` |
| `RecvNotice_ToggleChatEntry` | 0x00564FA0 | 0x164FA0 | thiscall | `(bool)` |
| `IncrementBusyCount` | 0x00565610 | 0x165610 | thiscall | |
| `DecrementBusyCount` | 0x00565630 | 0x165630 | thiscall | |
| `UpdateCursorState` | 0x005653D0 | 0x1653D0 | thiscall | |
| `QueryInterface` | 0x005651E0 | 0x1651E0 | thiscall | |
| `AddRef` | 0x0056F560 | 0x16F560 | thiscall | |
| `Release` | 0x00565140 | 0x165140 | thiscall | |
| `DeltaTimeToString` (static) | 0x00566BB0 | 0x166BB0 | cdecl | `(double, PStringBase<ushort>*)` |
| `UsageCallback` (static) | 0x005668C0 | 0x1668C0 | cdecl | `(PropertyCollection*)` |
| `TargetedUsageCallback` (static) | 0x00566700 | 0x166700 | cdecl | `(PropertyCollection*)` |
| `TargetedUsageConfirmation_ManaStone` | 0x00566EE0 | 0x166EE0 | thiscall | |
| `TargetedUsageConfirmation_Salvage` | 0x00567790 | 0x167790 | thiscall | |
| `UsageConfirmation_PKAltar` | 0x005671C0 | 0x1671C0 | thiscall | |
| `UsageConfirmation_NPKAltar` | 0x005673B0 | 0x1673B0 | thiscall | |
| `UsageConfirmation_VolatileRare` | 0x005675A0 | 0x1675A0 | thiscall | |
| `ExamineSpell` | 0x00565810 | 0x165810 | thiscall | `(uint spellID)` |
| `ExecuteTargetModeForItem` | 0x005658D0 | 0x1658D0 | thiscall | `(uint itemID, Target_Mode)` |
| `ExecuteTargetModeForSpell` | 0x00565910 | 0x165910 | thiscall | `(uint spellID, Target_Mode)` |
| `GetUISoundTable` | 0x00564D50 | 0x164D50 | thiscall | |
| `AttemptSellToVendor` | 0x00564DB0 | 0x164DB0 | thiscall | `(uint vendorID, uint objectID)` |
| `Handle_Character__ReturnPing` | 0x00564E30 | 0x164E30 | thiscall | no stack args; live body ends in bare `ret` |

UNVERIFIED: `Handle_Misc__PortalStorm`.

---

## Proto_UI

Static namespace for network send helpers.

### Globals

| name | VA | RVA | type |
|---|---|---|---|
| `eventCounter_` | 0x00846F38 | 0x446F38 | `UInt32*` |
| `m_UnorderedStamp` | 0x00846F3C | 0x446F3C | `UInt16*` |

### Function table

| function | VA | RVA | conv |
|---|---|---|---|
| `GetNextUICounter` | 0x005473A0 | 0x1473A0 | cdecl |
| `SetEventCounter` | 0x005473C0 | 0x1473C0 | cdecl |
| `UICounterFailedSend` | 0x005473B0 | 0x1473B0 | cdecl |
| `SendBlob` | 0x00547300 | 0x147300 | cdecl |
| `SendToWeenie` | 0x005473D0 | 0x1473D0 | cdecl |
| `SendToControl` | 0x00547440 | 0x147440 | cdecl |
| `SendToLogon` | 0x005474B0 | 0x1474B0 | cdecl |
| `SendToDatabase` | 0x00547520 | 0x147520 | cdecl |
| `SendEnterWorldRequest` | 0x005475C0 | 0x1475C0 | cdecl |
| `LogOffCharacter` | 0x005475E0 | 0x1475E0 | cdecl |
| `SendAdminGetServerVersion` | 0x00547610 | 0x147610 | cdecl |
| `SendCharGenResult` | 0x00547630 | 0x147630 | cdecl |
| `SendDeleteCharacter` | 0x005476F0 | 0x1476F0 | cdecl |
| `SendEnterWorld` | 0x00547780 | 0x147780 | cdecl |
| `SendFriendsCommand` | 0x00547810 | 0x147810 | cdecl |
| `SendForceObjdesc` | 0x00547590 | 0x147590 | cdecl |
| `SendAdminRestoreCharacter` | 0x005478B0 | 0x1478B0 | cdecl |

---

## UIRegion

Size: 0x1A0 (verified annotation in source).

### Fields (explicit offsets from source)

| offset | field | C# type | notes |
|---|---|---|---|
| 0x00 | uIListener | UIListener | base; see UIListener struct |
| 0x7C | m_box | Box2D | region bounding box |
| 0x8C | m_ptTilingOffset | tagPOINT | tiling pixel offset |
| 0x94 | m_zlevel | Int32 | Z-order |
| 0x98 | m_image | Graphic* | primary image |
| 0x9C | m_alphaImage | Graphic* | alpha mask image |
| 0xA0 | m_alphaBlendMod | Single | alpha blend multiplier |
| 0xA4 | m_Flags | UInt32 | bitfield -- see below |
| 0xA8 | m_eBlitMode | BlitMode | enum |
| 0xAC | m_parent | UIRegion* | parent region |
| 0xB0 | m_object | UIObject* | associated UIObject |
| 0xB4 | m_children | HashList\<Int32,Int32\> | child regions |
| 0x190 | m_mouseDownTable | HashSet\<UInt32\> | which buttons are down |

**m_Flags bitfield** (bits 0-7):
```
bit0 m_mouseOverTop
bit1 m_visible
bit2 m_transparent
bit3 m_bEraseBackground
bit4 m_mouseOver
bit5 m_bTooltip
bit6 m_bBlockClicks
bit7 m_bDrawAfterChildren
```

### UIRegion function table (static function pointer fields)

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| `__Ctor` | 0x006A0F70 | 0x2A0F70 | thiscall | `UIRegion(UIRegion* parent, int x, int y, int w, int h)` |
| `__Dtor` | 0x006A1070 | 0x2A1070 | thiscall | `~UIRegion()` |
| `__vecDelDtor` | 0x006A1340 | 0x2A1340 | thiscall | vector deleting dtor |
| `DrawSelf` | 0x006A0020 | 0x2A0020 | thiscall | `(Box2D*, Box2D*, SmartArray<Box2D>*, UISurface*)` |
| `DrawHere` | 0x006A08B0 | 0x2A08B0 | thiscall | `(Box2D*, Box2D*, SmartArray<Box2D>*, UISurface*)` |
| `DrawChildren` | 0x006A0B20 | 0x2A0B20 | thiscall | `(Box2D*, Box2D*, SmartArray<Box2D>*, UISurface*)` |
| `EraseSelf` | 0x0069FFE0 | 0x29FFE0 | thiscall | `(Box2D*, Box2D*, SmartArray<Box2D>*, UISurface*)` |
| `EraseBackground` | 0x0069FBF0 | 0x29FBF0 | thiscall | `(Box2D*, UISurface*)` |
| `SetVisible` | 0x006A0D50 | 0x2A0D50 | thiscall | `(bool)` |
| `SetImage` | 0x006A0610 | 0x2A0610 | thiscall | `(Graphic*)` |
| `SetImageByDID` | 0x006A07E0 | 0x2A07E0 | thiscall | `(DID, uint drawMode)` |
| `SetAlphaImageByDID` | 0x0069FEB0 | 0x29FEB0 | thiscall | `(DID)` |
| `ClearImage` | 0x006A0660 | 0x2A0660 | thiscall | `()` |
| `ClearAlphaImage` | 0x0069FBD0 | 0x29FBD0 | thiscall | `()` |
| `MoveTo` | 0x006A06B0 | 0x2A06B0 | thiscall | `(int x, int y)` |
| `ResizeTo` | 0x006A0740 | 0x2A0740 | thiscall | `(int w, int h)` |
| `SetParent` | 0x006A04E0 | 0x2A04E0 | thiscall | `(UIRegion*)` |
| `AddChild` | 0x006A1580 | 0x2A1580 | thiscall | `(UIRegion*)` |
| `RemoveChild` | 0x006A1150 | 0x2A1150 | thiscall | `(UIRegion*)` |
| `BringToFront` (child overload) | 0x006A1610 | 0x2A1610 | thiscall | `(UIRegion* child)` |
| `ForceUpdate` | 0x006A0C10 | 0x2A0C10 | thiscall | `(uint flags)` |
| `GetSurfaceBox` | 0x0069FDA0 | 0x29FDA0 | thiscall | `(Box2D* result) -> Box2D*` |
| `GetScreenX0` | 0x0069FE00 | 0x29FE00 | thiscall | `() -> int` |
| `GetScreenY0` | 0x0069FE30 | 0x29FE30 | thiscall | `() -> int` |
| `GetWidth` | 0x0069FE60 | 0x29FE60 | thiscall | `() -> int` |
| `GetHeight` | 0x0069FE70 | 0x29FE70 | thiscall | `() -> int` |
| `CompareZLevel` | 0x0069FE80 | 0x29FE80 | thiscall | `(UIRegion*) -> int` |
| `MouseDown` | 0x006A0EA0 | 0x2A0EA0 | thiscall | `(uint x, uint y, uint btn)` |
| `MouseUp` | 0x006A0EC0 | 0x2A0EC0 | thiscall | `(uint x, uint y, uint btn)` |
| `MouseOver` | 0x0045F970 | 0x05F970 | thiscall | `(bool)` |
| `MouseOverTop` | 0x0045F990 | 0x05F990 | thiscall | `(bool)` |
| `IsMouseDown` | 0x004637F0 | 0x0637F0 | thiscall | `(uint button) -> bool` |
| `GetObjectA` | 0x004592B0 | 0x0592B0 | thiscall | `() -> UIObject*` |
| `SetClampGameViewEdge` | 0x0069FC70 | 0x29FC70 | thiscall | `(uint edge)` |
| `SetShouldBlockClicks` | 0x0069FC50 | 0x29FC50 | thiscall | `(bool)` |
| `SetShouldEraseBackground` | 0x00464A80 | 0x064A80 | thiscall | `(bool)` |
| `SetTooltipOn` | 0x0045F9B0 | 0x05F9B0 | thiscall | `(bool)` |

UNVERIFIED: `BringToFront` (no-arg self overload), `PointIsOverRegion`, `GetObjectX0`, `GetObjectY0`, `GetObjectBox`, `GetClipBox`, `GetScreenX1`, `GetScreenY1`, `GetScreenClipBox`, `NotifyMouseDown`, `NotifyMouseUp`, `NotifyMouseMove`, `NotifyMouseTap`, `SetAlphaBlendMod`, `SetBlitMode`, `SetTilingOffset`, `AddDirtyRect`, `MakeRootDirtyHere`.

---

## UIElement

Bases: `UIRegion`

### Fields (extends UIRegion at offset 0x00)

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.  Fabricated numeric offsets are omitted because the struct contains bool/byte/short/mixed types and embedded structs of variable size.

| # | field | C# type | notes |
|---|---|---|---|
| 1 | a0 | UIRegion | base (0x1A0 bytes) |
| 2 | m_itemDragged | UIElement* | currently dragged item |
| 3 | m_pFocusElement | UIElement* | focused child |
| 4 | m_mediaMachine | MediaMachine | animation player |
| 5 | m_layout | LayoutDesc* | DAT-sourced layout data |
| 6 | m_desc | ElementDesc | data-driven element descriptor |
| 7 | m_state | UInt32 | current state ID |
| 8 | m_curStateDesc | StateDesc* | resolved current StateDesc |
| 9 | m_instanceProperties | PropertyCollection | instance property overrides |
| 10 | m_currentBorder | BorderLocation | enum -- active resize border |
| 11 | m_DragStartX | int | drag start X |
| 12 | m_DragStartY | int | drag start Y |
| 13 | m_DragStartHeight | int | |
| 14 | m_DragStartWidth | int | |
| 15 | m_mouseInitialX | int | |
| 16 | m_mouseInitialY | int | |
| 17 | m_dragDropCallback | `bool(__cdecl*)(UIElement*, UIElement*)` | static cdecl callback |
| 18 | m_defaultLocation | UILocationData | saved/default position |
| 19 | m_TTText | StringInfo | tooltip text |
| 20 | m_bShouldBeMouseVisible | sbyte | |
| 21 | m_bIsMouseVisible | sbyte | |
| 22 | m_cursorHotX | int | |
| 23 | m_cursorHotY | int | |
| 24 | m_cursorDID | UInt32 | cursor DID |
| 25 | m_nFlags | UInt32 | bitfield -- 25 documented bits |
| 26 | m_eClampGameView | UInt32 | clamp-to-game-view edge enum |
| 27 | m_surfaceBox | Box2D | surface bounding box |
| 28 | m_hashListeners | HashSet\<PTR\<UIListener\>\> | registered message listeners |
| 29 | m_iterListeners | HashSetIterator\<PTR\<UIListener\>\> | |
| 30 | m_idInputMap | UInt32 | input map ID |

**m_nFlags bitfield** (bits 0-24):
```
bit0  m_bResizeLine       bit1  m_bDragable         bit2  m_bActivatable
bit3  m_bActivateOnShow   bit4  m_bSaveLocation     bit5  m_bSaveSize
bit6  m_bSaveVisible      bit7  m_bContextMenu      bit8  m_bNotifyOnDraw
bit9  m_bNotifyOnResize   bit10 m_bNotifyOnMove     bit11 m_bNotifyOnParentChange
bit12 m_bNotifyOnCreate   bit13 m_bNotifyOnMouseMove bit14 m_bShouldOwnObject
bit15 m_bObjectIsTemporary bit16 m_bDoesOwnObject   bit17 m_bIsInitialized
bit18 m_bIsMoving         bit19 m_bIsResizing       bit20 m_bIsActive
bit21 m_bIsRootElement    bit22 m_bWantsFocus       bit23 m_bWantsDblClicks
bit24 m_bNotifyOnHover
```

### UIElement function table

| function | VA | RVA | conv |
|---|---|---|---|
| `__Ctor` | 0x00464900 | 0x064900 | thiscall |
| `GetRootElement` | 0x0045FB30 | 0x05FB30 | thiscall |
| `PostInit` | 0x004639A0 | 0x0639A0 | thiscall |
| `Initialize` | 0x00462D70 | 0x062D70 | thiscall |
| `SetState` | 0x00464FA0 | 0x064FA0 | thiscall |
| `DeleteChildren` | 0x00464CD0 | 0x064CD0 | thiscall |
| `GetChild` | 0x00463BA0 | 0x063BA0 | thiscall |
| `GetChildRecursive` | 0x00463C00 | 0x063C00 | thiscall |
| `GetFirstChildElement` | 0x00464110 | 0x064110 | thiscall |
| `GetNextChildElement` | 0x00464490 | 0x064490 | thiscall |
| `GetPrevChildElement` | 0x004644F0 | 0x0644F0 | thiscall |
| `GetAncestorByID` | 0x0045FB80 | 0x05FB80 | thiscall |
| `IsAncestorOfMe` | 0x0045FBB0 | 0x05FBB0 | thiscall |
| `FindRelative` | 0x00464690 | 0x064690 | thiscall |
| `BroadcastElementMessage` | 0x00460410 | 0x060410 | thiscall |
| `ListenToElementMessage` | 0x00462420 | 0x062420 | thiscall |
| `ForwardElementMessage` | 0x00462C00 | 0x062C00 | thiscall |
| `RegisterForElementMessages` | 0x00464AD0 | 0x064AD0 | thiscall |
| `UnregisterForElementMessages` | 0x00464B00 | 0x064B00 | thiscall |
| `MouseDown` | 0x00460FF0 | 0x060FF0 | thiscall |
| `MouseUp` | 0x00463A70 | 0x063A70 | thiscall |
| `MouseMove` | 0x004633F0 | 0x0633F0 | thiscall |
| `MouseTap` | 0x004610C0 | 0x0610C0 | thiscall |
| `MouseHover` | 0x00462600 | 0x062600 | thiscall |
| `MouseOver` | 0x00461680 | 0x061680 | thiscall |
| `MouseOverTop` | 0x004616B0 | 0x0616B0 | thiscall |
| `SetMediaImage` | 0x00463C80 | 0x063C80 | thiscall |
| `SetMediaImageForState` | 0x00463D10 | 0x063D10 | thiscall |
| `SetTooltip` | 0x004618A0 | 0x0618A0 | thiscall |
| `ClearTooltip` | 0x004626C0 | 0x0626C0 | thiscall |
| `StartTooltipAtMouse` | 0x00460E50 | 0x060E50 | thiscall |
| `SetAttribute_Enum` | 0x00460470 | 0x060470 | thiscall |
| `SetAttribute_Int` | 0x004606B0 | 0x0606B0 | thiscall |
| `SetAttribute_DataID` | 0x004608D0 | 0x0608D0 | thiscall |
| `SetAttribute_StringInfo` | 0x004605F0 | 0x0605F0 | thiscall |
| `SetAttribute_InstanceID` | 0x00460530 | 0x060530 | thiscall |
| `GetAttribute_Enum` | 0x00460990 | 0x060990 | thiscall |
| `GetAttribute_Int` | 0x00460B30 | 0x060B30 | thiscall |
| `GetAttribute_DataID` | 0x00460D80 | 0x060D80 | thiscall |
| `GetAttribute_Float` | 0x00460BF0 | 0x060BF0 | thiscall |
| `GetAttribute_Bool` | 0x00460CC0 | 0x060CC0 | thiscall |
| `GetAttribute_InstanceID` | 0x00460A60 | 0x060A60 | thiscall |
| `SetProperty` | 0x00464C90 | 0x064C90 | thiscall |
| `InqProperty` | 0x00463A00 | 0x063A00 | thiscall |
| `ContainsProperty` | 0x00464430 | 0x064430 | thiscall |
| `InqAvailableProperties` | 0x004625B0 | 0x0625B0 | thiscall |
| `OnSetAttribute` | 0x00462E60 | 0x062E60 | thiscall |
| `SetVisible` (inherited) | 0x006A0D50 | 0x2A0D50 | thiscall |
| `IsVisible` | 0x004603A0 | 0x0603A0 | thiscall |
| `TakeFocus` | 0x004602C0 | 0x0602C0 | thiscall |
| `RelinquishFocus` | 0x00461EC0 | 0x061EC0 | thiscall |
| `GetHasFocus` | 0x00460310 | 0x060310 | thiscall |
| `GetFocusDescendant` | 0x00460330 | 0x060330 | thiscall |
| `SetActivatable` | 0x004592D0 | 0x0592D0 | thiscall |
| `GetActivatable` | 0x00464AA0 | 0x064AA0 | thiscall |
| `Deactivate` | 0x00461E30 | 0x061E30 | thiscall |
| `OnAction` | 0x0045FCA0 | 0x05FCA0 | thiscall |
| `KeyDown` | 0x004611A0 | 0x0611A0 | thiscall |
| `SetDragable` | 0x0045F9D0 | 0x05F9D0 | thiscall |
| `DragItem` | 0x004616E0 | 0x0616E0 | thiscall |
| `GetDragAndDropCatcher` | 0x004617D0 | 0x0617D0 | thiscall |
| `MoveTo` | 0x004634C0 | 0x0634C0 | thiscall |
| `ResizeTo` | 0x00463D60 | 0x063D60 | thiscall |
| `CenterAt` | 0x004600D0 | 0x0600D0 | thiscall |
| `StartResizing` | 0x0045FD80 | 0x05FD80 | thiscall |
| `StopResizing` | 0x0045FE40 | 0x05FE40 | thiscall |
| `StopMovement` | 0x0045FF00 | 0x05FF00 | thiscall |
| `SetCursor` | 0x00460030 | 0x060030 | thiscall |
| `UnSetCursor` | 0x00460060 | 0x060060 | thiscall |
| `HasCursor` | 0x00464AB0 | 0x064AB0 | thiscall |
| `SetMouseVisible` | 0x00461F10 | 0x061F10 | thiscall |
| `GetShouldBeMouseVisible` | 0x00460290 | 0x060290 | thiscall |
| `UpdateMouseVisibility` | 0x00460340 | 0x060340 | thiscall |
| `SetContextMenu` | 0x0045FA90 | 0x05FA90 | thiscall |
| `SetIsRootElement` | 0x004601E0 | 0x0601E0 | thiscall |
| `SetActivateOnShow` | 0x0045F9F0 | 0x05F9F0 | thiscall |
| `SetSaveLocation` | 0x0045FA10 | 0x05FA10 | thiscall |
| `SetSaveSize` | 0x0045FA30 | 0x05FA30 | thiscall |
| `SetNotifyOnMove` | 0x0045FA70 | 0x05FA70 | thiscall |
| `SetNotifyOnResize` | 0x0045FA50 | 0x05FA50 | thiscall |
| `SetShouldOwnObject` | 0x00461CB0 | 0x061CB0 | thiscall |
| `SetObjectIsTemporary` | 0x004592F0 | 0x0592F0 | thiscall |
| `GetShouldOwnObject` | 0x004601D0 | 0x0601D0 | thiscall |
| `SetUIObject` | 0x00461BA0 | 0x061BA0 | thiscall |
| `MakeUIObject` | 0x00461920 | 0x061920 | thiscall |
| `GetObjectScale` | 0x00462040 | 0x062040 | thiscall |
| `UpdateObjectScale` | 0x004620C0 | 0x0620C0 | thiscall |
| `GetSurfaceBox` | 0x00462220 | 0x062220 | thiscall |
| `UpdateSurfaceBox` | 0x00462270 | 0x062270 | thiscall |
| `SetClampGameViewEdge` | 0x00460370 | 0x060370 | thiscall |
| `GetParent` | 0x005C8120 | 0x1C8120 | thiscall |
| `BringChildToTop` | 0x00465610 | 0x065610 | thiscall |
| `MatchElement` | 0x00465330 | 0x065330 | thiscall |
| `DefElementMessageHandler` | 0x0045FD10 | 0x05FD10 | thiscall |
| `GetCurrentPosition` | 0x00460180 | 0x060180 | thiscall |
| `GetOriginalPosition` | 0x00460110 | 0x060110 | thiscall |
| `UpdateForScreenPositionChange` | 0x00463FB0 | 0x063FB0 | thiscall |
| `UpdateForParentVisibilityChange` | 0x00464090 | 0x064090 | thiscall |
| `UnregisterInputMaps` | 0x0045FC50 | 0x05FC50 | thiscall |
| `AddToDeleteQueue` | 0x00460250 | 0x060250 | thiscall |
| `RegisterElementClass` (static) | 0x00460270 | 0x060270 | cdecl |

---

## UIListener

| # | field | C# type | notes |
|---|---|---|---|
| 1 | iInputActionCallback | IInputActionCallback | base |
| 2 | m_hashElementsRegisteredWith | HashSet\<Int32\> | UIElement set |
| 3 | m_tsSerialNumberLastListenedTo | CTimestamp\_unsigned\_long\_0\_ | timestamp |

---

## UISurface

| # | field | C# type | notes |
|---|---|---|---|
| 1 | _ref | Turbine_RefCount | |
| 2 | m_pLocalTexture | RenderTexture* | |
| 3 | m_pLocalSurface | RenderSurface* | |
| 4 | m_pRemoteTexture | RenderTexture* | |
| 5 | m_pVertexBuffer | RenderVertexBuffer* | |
| 6 | m_bHasAlpha | Byte | bool |
| 7 | m_nPhysicalWidth | UInt32 | |
| 8 | m_nPhysicalHeight | UInt32 | |
| 9 | m_IsInitialized | Byte | bool |

| function | VA | RVA | conv |
|---|---|---|---|
| `SetupVertexBuffer` | 0x00440820 | 0x040820 | thiscall |
| `DestroySurface` | 0x00440940 | 0x040940 | thiscall |
| `PrepareSurface` | 0x00440D20 | 0x040D20 | thiscall |
| `GetBestWidthHeight` (static) | 0x004409F0 | 0x0409F0 | cdecl |

UNVERIFIED: `__Ctor`, `CreateSurface`, `Resize`, `RefreshHardware`, `__vecDelDtor`, `IsPowerOfTwo`.

---

## LayoutDesc

| # | field | C# type | notes |
|---|---|---|---|
| 1 | dBObj | DBObj | DAT object header |
| 2 | m_displayWidth | UInt32 | |
| 3 | m_displayHeight | UInt32 | |
| 4 | m_elements | HashTable\<UInt32,ElementDesc\> | element descriptors by ID |
| 5 | m_strElementHeader | PStringBase\<Char\> | |
| 6 | m_strElementWHeader | PStringBase\<Char\> | wide version |
| 7 | m_strStateHeader | PStringBase\<Char\> | |
| 8 | m_strStateWHeader | PStringBase\<Char\> | |

---

## ElementDesc

| # | field | C# type | notes |
|---|---|---|---|
| 1 | stateDesc | StateDesc | embedded default state |
| 2 | m_elementID | UInt32 | corresponds to UIElementId |
| 3 | m_type | UInt32 | element type enum |
| 4 | m_engineType | UInt32 | |
| 5 | m_baseElement | UInt32 | base element ID |
| 6 | m_baseLayout | UInt32 | base layout DID |
| 7 | m_defaultState | UInt32 | |
| 8 | m_leftEdge | UInt32 | anchor |
| 9 | m_topEdge | UInt32 | anchor |
| 10 | m_rightEdge | UInt32 | anchor |
| 11 | m_bottomEdge | UInt32 | anchor |
| 12 | m_states | HashTable\<UInt32,Int32\> | state descriptors |
| 13 | m_children | HashTable\<UInt32,Int32\> | child element descriptors |
| 14 | m_uiReadOrder | UInt32 | |
| 15 | m_strComments | PStringBase\<Char\> | |
| 16 | m_strName | PStringBase\<Char\> | |

---

## StateDesc

| # | field | C# type | notes |
|---|---|---|---|
| 1 | vfptr | StateDesc::Vtbl* | |
| 2 | m_uiIncorporationFlags | UInt32 | see INCORPORATIONFLAGS |
| 3 | m_stateID | UInt32 | |
| 4 | m_bIsCode | Byte | bool |
| 5 | m_bPassToChildren | Byte | bool |
| 6 | m_x | int | |
| 7 | m_y | int | |
| 8 | m_width | int | |
| 9 | m_height | int | |
| 10 | m_zLevel | int | |
| 11 | m_properties | PropertyCollection | |
| 12 | m_media | SmartArray\<PTR\<MediaDesc\>\> | animation steps |

**StateDesc::Vtbl** (instance vtable):
`__vecDelDtor`, `GetSubDataIDs`, `ToFileNode`, `FromFileNode`, `PositionToFileNode`, `HandleNode`, `CheckFFN`, `UpdateSizeAndPosition`

**INCORPORATIONFLAGS** enum:
```
IF_PASSTOCHILDREN = 0x1
IF_X              = 0x2
IF_Y              = 0x4
IF_WIDTH          = 0x8
IF_HEIGHT         = 0x10
IF_ZLEVEL         = 0x20
```

Key functions: `__Ctor`=0x0069D010/0x29D010, `Incorporate`=0x0069DB30/0x29DB30, `FromFileNode`=0x0069D640/0x29D640, `ContainsProperty`=0x0069D8D0/0x29D8D0, `SetMediaImage`=0x0069D8E0/0x29D8E0, `PositionToFileNode`=0x0069D060/0x29D060, `operator=`=0x0069DBB0/0x29DBB0.

---

## MediaMachine

| # | field | C# type | notes |
|---|---|---|---|
| 1 | uIListener | UIListener | base |
| 2 | m_owner | UIElement* | owning element |
| 3 | m_array | SmartArray\<PTR\<MediaDesc\>\> | sequence of media steps |
| 4 | m_curIndex | UInt32 | current step index |

---

## MediaDesc (vtable)

`MediaDescVtbl` contains:
`__vecDelDtor`, (3 padding slots), `DynamicCast_Anim`, `DynamicCast_Image`, `DynamicCast_Alpha`, `DynamicCast_Pause`, `DynamicCast_Jump`, `DynamicCast_Message`, `DynamicCast_Sound`, `DynamicCast_State`, `DynamicCast_Movie`, `DynamicCast_Cursor`, `DynamicCast_Fade`, `GetDuration`, `ToFileNode`, `FromFileNode`

Concrete subtypes: `MD_Data_Anim` (frames array, duration, start time), `MD_Data_Image` (DID, drawMode), `MD_Data_Alpha` (DID), `MD_Data_Pause` (min/max/endTime), `MD_Data_Jump` (index, probability), `MD_Data_Message` (messageID, probability), `MD_Data_Sound` (DID, SoundType), `MD_Data_State` (stateID, probability), `MD_Data_Movie` (filename, stretch, MovieTheatre*), `MD_Data_Cursor` (DID, hotX, hotY), `MD_Data_Fade` (startAlpha, endAlpha, duration, startTime).

---

## UIObject

| # | field | C# type | notes |
|---|---|---|---|
| 1 | _ref | Turbine_RefCount | |
| 2 | m_bVisible | Byte | |
| 3 | m_bTemporary | Byte | |
| 4 | m_eClampGameView | UInt32 | edge clamp enum |
| 5 | m_nDepth | Int32 | render depth |
| 6 | m_tTouchTime | Double | |
| 7 | m_nVirtualX/Y/Width/Height | UInt32 | virtual screen coords |
| 8 | m_vScale | Vector3 | |
| 9 | m_pOwner | UIRegion* | |
| 10 | m_dirtyRects | SmartArray\<Box2D\> | |

---

## StringInfo

| # | field | C# type | notes |
|---|---|---|---|
| 1 | m_strToken | PStringBase\<byte\> | string table token |
| 2 | m_stringID | UInt32 | string ID |
| 3 | m_tableID | UInt32 | string table ID |
| 4 | m_variables | HashTable\<UInt32,StringInfoData\> | format variables |
| 5 | m_LiteralValue | PStringBase\<UInt16\> | literal override (wide) |
| 6 | m_Override | byte | bool |
| 7 | m_strEnglish | PStringBase\<byte\> | fallback |
| 8 | m_strComment | PStringBase\<byte\> | |

---

## UILocationData

| # | field | C# type | notes |
|---|---|---|---|
| 1 | m_x0 | Single | left |
| 2 | m_y0 | Single | top |
| 3 | m_x1 | Single | right |
| 4 | m_y1 | Single | bottom |
| 5 | m_shown | Byte | bool -- saved visibility |

---

## UIElementMessageInfo

| # | field | C# type | notes |
|---|---|---|---|
| 1 | idElement | UInt32 | sender element ID |
| 2 | pElement | UIElement* | sender |
| 3 | idMessage | UInt32 | message type |
| 4 | dwParam1 | UInt32 | |
| 5 | dwParam2 | UInt32 | |
| 6 | ptWindow | tagPOINT | mouse pos in window coords |
| 7 | ptElement | tagPOINT | mouse pos in element coords |
| 8 | tsSerialNumber | CTimestamp | sequence number |

---

## NoticeHandler (vtable)

`NoticeHandler::Vtbl` (23 slots):
`IsEngine`, (2 gap bytes), `RecvNotice_RuntimeDDDStatus`, `RecvNotice_ItemAttributesChanged`, `RecvNotice_ServerSaysAttemptFailed`, `RecvNotice_ServerSaysMoveItem`, `RecvNotice_SetSelectedItem`, `RecvNotice_CharacterError`, `RecvNotice_ServerDied`, `RecvNotice_WorldName`, `RecvNotice_BeingDeleted`, `RecvNotice_CreateObject`, `RecvNotice_CloseDialog`, `RecvNotice_DisplayFinalStringInfo`, `RecvNotice_DisplayStringInfo`, `RecvNotice_DisplayWeenieError`, `RecvNotice_OpenDialog`, `RecvNotice_SmartBoxObjectFound`, `RecvNotice_TextTag_DIDClick`, `RecvNotice_TextTag_IIDClick`, `RecvNotice_TextTag_IIDEnumClick`, `RecvNotice_TextTag_IIDStringClick`, `RecvNotice_UpdateGameView`

Concrete implementations (verified VAs): `RecvNotice_DisplayFinalStringInfo`=0x004015F0/0x0015F0, `RecvNotice_ServerSaysMoveItem`=0x004015E0/0x0015E0.

---

## NoticeRegistrar

| # | field | C# type | notes |
|---|---|---|---|
| 1 | vfptr | Vtbl* | |
| 2 | m_handlers | HashTable\<UInt32,PTR\<List\<PTR\<NoticeHandler\>\>\>\>* | event -> handler list |

**Vtbl**: `__vecDelDtor`, `RegisterNoticeHandler`, `UnRegisterNoticeHandler`, `UnRegisterAllNoticeHandlers`, `GetNoticeHandlers`

| function | VA | RVA | conv |
|---|---|---|---|
| `__Ctor` | 0x0043C480 | 0x03C480 | thiscall |
| `DestroyHandlers` | 0x0043C500 | 0x03C500 | thiscall |
| `RegisterNoticeHandler` | 0x0043C870 | 0x03C870 | thiscall |
| `UnRegisterNoticeHandler` | 0x0043C660 | 0x03C660 | thiscall |
| `UnRegisterAllNoticeHandlers` | 0x0043C6A0 | 0x03C6A0 | thiscall |
| `GetNoticeHandlers` | 0x0043C730 | 0x03C730 | thiscall |

---

## GlobalEventHandler

Bases: `NoticeRegistrar`

| function | VA | RVA | conv |
|---|---|---|---|
| `__Ctor` | 0x0043C640 | 0x03C640 | thiscall |
| `GetGlobalEventHandler` (static) | 0x0043C680 | 0x03C680 | cdecl |

Global: `geh` at VA 0x00838374 (RVA 0x438374) -- pointer to the singleton (dereference to get `GlobalEventHandler*`).

---

## gmGlobalEventHandler

Bases: `GlobalEventHandler`

| function | VA | RVA | conv |
|---|---|---|---|
| `gmGetGlobalEventHandler` (static) | 0x0047A810 | 0x07A810 | cdecl |

UNVERIFIED: `__Ctor`.

---

## DragDropInfo

| # | field | C# type | notes |
|---|---|---|---|
| 1 | a0 | Turbine_RefCount | |
| 2 | element | UIElement* | dragged element |
| 3 | owner | UIElement* | drag source |
| 4 | catcher | UIElement* | drop target |
| 5 | success | Byte | bool |

---

## UIElement_SmartBoxWrapper_SearchReason enum

```
sr_None        = 0
sr_MouseOver   = 1
sr_Select      = 2
sr_Examine     = 3
sr_Use         = 4
sr_Drop        = 5
sr_Drag        = 6
sr_TargetedUse = 7
```

---

## UIElement_SmartBoxWrapper

| # | field | C# type | notes |
|---|---|---|---|
| 1 | b | gmNoticeHandler | notice handler |
| 2 | a | UIElement_Field | base element |
| 3 | m_cFlipCount | uint | SmartBox flip counter |
| 4 | m_timeNextFlip | double | |
| 5 | m_iidUnderMouse | uint | object IID under cursor |
| 6 | m_iidSelectedObject | uint | selected object IID |
| 7 | m_SearchReason | SearchReason | enum |
| 8 | m_fMouseMovementActive | bool | |
| 9 | m_fMouseMovementInProgress | bool | |
| 10 | m_CurrentSection | SECTION_3D | |
| 11 | m_dropItemID | uint | |
| 12 | m_targetMode | uint | |
| 13 | m_dragIcon | UIElement* | drag icon element |

---

## gmSmartBoxUI

| # | field | C# type | notes |
|---|---|---|---|
| 1 | m_pSmartBoxWrapper | UIElement_SmartBoxWrapper* | |
| 2 | m_pSmartBox | SmartBox* | the SmartBox singleton |
| 3 | teleportObj | CPhysicsObj* | |
| 4 | gameVDist | double | |

---

## gmDataPatchUI

The connect/patch progress screen.  Shown during server connection and patching.

| # | field | C# type | notes |
|---|---|---|---|
| 1 | a0 | UIMainFramework | framework base |
| 2 | a1 | CDDDStatusPlugin | download status plugin |
| 3 | a2 | gmNoticeHandler | notice handler |
| 4 | m_pPlayerSystem | CPlayerSystem* | |
| 5 | m_datapatchField | UIElement* | container field |
| 6 | m_connectText | UIElement_Text* | connection status text |
| 7 | m_patchText | UIElement_Text* | patch status text |
| 8 | m_patchMeter | UIElement* | progress bar element |
| 9 | m_fConnectLevel | float | 0.0-1.0 connect progress |
| 10 | m_fPatchLevel | float | 0.0-1.0 patch progress |
| 11 | m_expected | uint | expected bytes |
| 12 | m_recieved | uint | received bytes (sic -- typo in original) |
| 13 | m_timeNextDiskspaceCheck | double | |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

---

## Font

| # | field | C# type | notes |
|---|---|---|---|
| 1 | dBObj | DBObj | DAT object header |
| 2 | maxCharHeight | UInt32 | |
| 3 | maxCharWidth | UInt32 | |
| 4 | numCharacters | UInt32 | |
| 5 | CharDescs | FontCharDesc* | glyph descriptor array |
| 6 | m_NumHorizontalBorderPixels | UInt32 | |
| 7 | m_NumVerticalBorderPixels | UInt32 | |
| 8 | m_BaselineOffset | Int32 | |
| 9 | m_ForegroundSurfaceFileName | PStringBase\<Char\> | |
| 10 | m_ForegroundSurfaceDataID | UInt32 | DID |
| 11 | m_pForegroundSurface | RenderSurface* | |
| 12 | m_BackgroundSurfaceFileName | PStringBase\<Char\> | |
| 13 | m_BackgroundSurfaceDataID | UInt32 | DID |
| 14 | m_pBackgroundSurface | RenderSurface* | |
| 15 | minUnicodeChar | UInt16 | |
| 16 | maxUnicodeChar | UInt16 | |
| 17 | unicodeRangeLength | UInt32 | |
| 18 | CharacterMap | UInt16* | unicode -> CharDescs index |

**FontCharDesc**: `m_Unicode(UInt16)`, `m_OffsetX(UInt16)`, `m_OffsetY(UInt16)`, `m_Width(Char)`, `m_Height(Char)`, `m_HorizontalOffsetBefore(Char)`, `m_HorizontalOffsetAfter(Char)`, `m_VerticalOffsetBefore(Char)`.

---

## Notes / gotchas

- **`ClientUISystem::InitializeCameraSet(SmartBox*)`** at VA 0x00564F60 (RVA 0x164F60) is the integration point between the UI system and the camera bridge.  After this is called `m_pCameraSet` is valid.  `AccessCameraSet()` at 0x00564F90 returns it.

- `GlobalEventHandler::geh` at 0x00838374 stores a **pointer** -- dereference once to get the `GlobalEventHandler*`.

- `UIFlow::m_instance` at 0x0083E72C likewise stores a **pointer** -- dereference once.

- `ClientUISystem::s_pUISystem` at 0x00871354 likewise -- dereference once.

- `gmDataPatchUI::m_recieved` is misspelled in the original source (missing 'e').

- UIElementId contains interleaved legacy-low IDs (0x10000001-0x10000380 range) alongside the main block (0x10000382+); enum member ordering in the file is non-monotone for those ranges.

- `UIElement` function pointers are **instance methods** (called via `((delegate* unmanaged[Thiscall]<ref UIElement, ...>)0xADDR)(ref this, ...)`) while `UIRegion` function pointers are **static fields** (direct pointer assignment, called as `UIRegion.SetVisible(ptr, val)`).  This is a Chorizite binding artifact, not a difference in the underlying calling convention.

- `StateDesc` vtable has 4 `fixed int gap4[4]` bytes between `__vecDelDtor` and `GetSubDataIDs` -- those 4 slots are not named.
