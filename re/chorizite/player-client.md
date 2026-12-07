# Player / Client / CM Systems

RE reference for CPlayerSystem, Client/gmClient, and CM (client-manager) namespaces -- login,
world entry, player ID resolution, and the event/notice dispatch layer.

Source: `Chorizite.NativeClientBootstrapper/AcClient/Player.cs`,
`Chorizite.NativeClientBootstrapper/AcClient/Client.cs`,
`Chorizite.NativeClientBootstrapper/AcClient/CM.cs`

---

## Globals

| name | VA | RVA | type |
|---|---|---|---|
| `CPlayerSystem::s_pPlayerSystem` | `0x0087119C` | `0x47119C` | `CPlayerSystem**` |
| `Client::m_instance` | `0x008379E4` | `0x4379E4` | `Client**` |
| `IQueuedUIEventDeliverer::s_pInstance` | `0x00842454` | `0x442454` | `IQueuedUIEventDeliverer**` |
| `gmClient::sm_nFontFace` | `0x0081820C` | `0x41820C` | `UInt32*` |
| `gmClient::sm_nFontSize` | `0x00818210` | `0x418210` | `UInt32*` |

> `s_pPlayerSystem` RVA `0x47119C` matches the value already in `re/offsets/globals.md`.

---

## CPlayerSystem

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

### Struct fields

| # | field | C# type | C++ type / notes |
|---|---|---|---|
| 1 | `a0` | `ClientSystem` | embedded base |
| 2 | `a1` | `IInputActionCallback` | embedded |
| 3 | `a2` | `QualityChangeHandler` | embedded |
| 4 | `a3` | `ObjectRangeHandler` | embedded |
| 5 | `m_cTurbineRefCount` | `Turbine_RefCount` | embedded |
| 6 | `account_` | `accountID` | embedded |
| 7 | `m_pCharGenState` | `ClientCharGenState*` | pointer |
| 8 | `playerModule` | `CPlayerModule` | embedded |
| 9 | `playerID` | `UInt32` | local player IID |
| 10 | `m_accountHasThroneofDestiny` | `Byte` | bool |
| 11 | `logOnRequestTime` | `Double` | 8-byte |
| 12 | `logOffRequestTime` | `Double` | 8-byte |
| 13 | `logOffTime` | `Double` | 8-byte |
| 14 | `deleteCharRequestTime` | `Double` | 8-byte |
| 15 | `fReadyToEnterGame` | `Byte` | bool |
| 16 | `awaitingLogOn` | `Byte` | bool |
| 17 | `sendLoginCompletePending` | `Byte` | bool |
| 18 | `initialLoginComplete` | `Byte` | bool |
| 19 | `allContainedObjectsReceived` | `Byte` | bool |
| 20 | `player_initialized` | `Byte` | bool |
| 21 | `player_desc_received` | `Byte` | bool |
| 22 | `playerInitTime` | `Double` | 8-byte |
| 23 | `loggingOff` | `Byte` | bool |
| 24 | `logOffRequested` | `Byte` | bool |
| 25 | `connectionLost` | `Byte` | bool |
| 26 | `awaitingExpiration` | `Byte` | bool |
| 27 | `expirationTime` | `Double` | 8-byte |
| 28 | `inventoryMask` | `UInt32` | |
| 29 | `clothingPriorityMask` | `UInt32` | |
| 30 | `teleportInProgress` | `Byte` | bool |
| 31 | `m_fLoad` | `Single` | float |
| 32 | `m_layoutFromFile` | `Byte` | bool |
| 33 | `lastFullyMergedSrcID` | `UInt32` | |
| 34 | `lastFullyMergedDstID` | `UInt32` | |
| 35 | `m_invSlotModule` | `CInvSlotModule` | embedded (24 x ptr slots) |
| 36 | `blockingID` | `UInt32` | |
| 37 | `blockedID` | `UInt32` | |
| 38 | `blockingDestID` | `UInt32` | |
| 39 | `blockedSpellTargetID` | `UInt32` | |
| 40 | `blockedSpellID` | `UInt32` | |
| 41 | `blockedSide` | `UI_SLOT_SIDE` | enum |
| 42 | `unblockAttemptNum` | `int` | |
| 43 | `mOpenContainerID` | `UInt32` | |
| 44 | `pending_components_list` | `NIList<UInt32>` | embedded |
| 45 | `componentTracker` | `ComponentTracker*` | pointer |
| 46 | `m_objectRangeCheckList` | `_List<ObjectRangeInfo>` | embedded |
| 47 | `m_contractTrackerTable` | `CContractTrackerTable` | embedded |

### Functions

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| `__Ctor` | `0x005611E0` | `0x1611E0` | thiscall | `void CPlayerSystem::CPlayerSystem()` |
| `GetPlayerSystem` (static) | `0x0055E1D0` | `0x15E1D0` | cdecl | `CPlayerSystem* CPlayerSystem::GetPlayerSystem()` |
| `AccountHasThroneOfDestiny` | `0x0055E470` | `0x15E470` | thiscall | `bool()` |
| `AddRef` | `0x0055F0D0` | `0x15F0D0` | thiscall | `unsigned int()` |
| `Release` | `0x00561400` | `0x161400` | thiscall | `unsigned int()` |
| `QueryInterface` | `0x0055F0E0` | `0x15F0E0` | thiscall | `TResult*(TResult*, Turbine_GUID*, void**)` |
| `Begin` | `0x0055E130` | `0x15E130` | thiscall | `void()` |
| `End` | `0x00561430` | `0x161430` | thiscall | `void()` |
| `UseTime` | `0x00563EB0` | `0x163EB0` | thiscall | `void()` |
| `OnShutdown` | `0x0055FA60` | `0x15FA60` | thiscall | `void()` |
| `LogOnCharacter` | `0x00560600` | `0x160600` | thiscall | `bool(unsigned int i_iidAvatar)` |
| `LogOffCharacter` | `0x005642C0` | `0x1642C0` | thiscall | `void(bool _immediate)` |
| `ExecuteLogOff` | `0x0055E4A0` | `0x15E4A0` | thiscall | `void()` |
| `RequestLogOff` | `0x00563B70` | `0x163B70` | thiscall | `void()` |
| `SetLogOffStarted` | `0x0055E4F0` | `0x15E4F0` | thiscall | `void()` |
| `DeleteCharacter` | `0x005605A0` | `0x1605A0` | thiscall | `void(unsigned int i_iidAvatar)` |
| `RestoreCharacter` | `0x0055E480` | `0x15E480` | thiscall | `void(unsigned int i_iidAvatar)` |
| `InitializePlayer` | `0x00564310` | `0x164310` | thiscall | `void()` |
| `OnBeginCharacterSession` | `0x0055F410` | `0x15F410` | thiscall | `void()` |
| `OnEndCharacterSession` | `0x00563610` | `0x163610` | thiscall | `void()` |
| `AttemptSendLoginCompleteNotification` | `0x00563CC0` | `0x163CC0` | thiscall | `void()` |
| `SendLoginCompleteNotification` | `0x00563C30` | `0x163C30` | thiscall | `void()` |
| `Handle_Login__CharacterSet` | `0x00560440` | `0x160440` | thiscall | `void(void* buff, unsigned int size)` |
| `Handle_PlayerDescription` | `0x00564440` | `0x164440` | thiscall | `void(void* buff, unsigned int size)` |
| `Handle_CharGenVerificationResponse` | `0x0055F620` | `0x15F620` | thiscall | `void(void* buff, unsigned int size)` |
| `Handle_CharacterDelete` | `0x0055E310` | `0x15E310` | thiscall | `void()` |
| `Handle_CharacterError` | `0x0055E2F0` | `0x15E2F0` | thiscall | `void(charError _error)` |
| `Handle_Character__EnterGame_ServerReady` | `(unverified)` | -- | thiscall | `unsigned int()` -- candidates .text:0055E4F0, .text:0055F210 |
| `Handle_AccountBanned` | `0x00563970` | `0x163970` | thiscall | `void(void* buff, unsigned int size)` |
| `Handle_AccountBooted` | `0x00563810` | `0x163810` | thiscall | `void(void* buff, unsigned int size)` |
| `Handle_AwaitingSubscriptionExpiration` | `0x0055E380` | `0x15E380` | thiscall | `void(unsigned int secondsRemaining)` |
| `Handle_Admin__Environs` | `0x0055EB40` | `0x15EB40` | thiscall | `unsigned int(const int environs_option)` |
| `InqPlayerCoords` | `0x00560E00` | `0x160E00` | thiscall | `bool(long double* x, long double* y)` |
| `IsOlthoi` (static) | `0x00560F80` | `0x160F80` | cdecl | `int()` |
| `IsOutside` | `0x0055E5C0` | `0x15E5C0` | thiscall | `bool()` |
| `GetCharGenState` | `0x0055E1E0` | `0x15E1E0` | thiscall | `ClientCharGenState*()` |
| `GetComponentTracker` | `0x0055E220` | `0x15E220` | thiscall | `ComponentTracker*()` |
| `GetRadarRadius` | `0x0055E5A0` | `0x15E5A0` | thiscall | `float()` |
| `ObjectIsWithinRadarRange` | `0x00560CE0` | `0x160CE0` | thiscall | `bool(unsigned int _objectID)` |
| `CalculateObjectRangeChecks` | `0x005600D0` | `0x1600D0` | thiscall | `void()` |
| `RegisterObjectRangeHandler` | `0x00561040` | `0x161040` | thiscall | `void(ObjectRangeHandler*, unsigned int, long double, bool, bool, long double, long double)` |
| `UnregisterObjectRangeHandler` | `0x0055F900` | `0x15F900` | thiscall | `void(ObjectRangeHandler*, unsigned int)` |
| `UnregisterAllObjectRangeHandlers` | `0x0055F930` | `0x15F930` | thiscall | `void(ObjectRangeHandler*)` |
| `OnObjectRangeExit` | `0x005615E0` | `0x1615E0` | thiscall | `void(unsigned int _objectID)` |
| `OnLoadChanged` | `0x00560280` | `0x160280` | thiscall | `bool()` |
| `OnQualityRemoved` | `0x00561660` | `0x161660` | thiscall | `void(CWeenieObject*, StatType, unsigned int)` |
| `RecvNotice_EnchantmentsChanged` | `0x005615D0` | `0x1615D0` | thiscall | `void()` |
| `RecvNotice_ItemAttributesChanged` | `0x005601D0` | `0x1601D0` | thiscall | `void(unsigned int, unsigned int)` |
| `RecvNotice_NewParentContainer` | `0x0055E270` | `0x15E270` | thiscall | `void(unsigned int)` |
| `RecvNotice_ServerSaysAttemptFailed` | `0x0055F1B0` | `0x15F1B0` | thiscall | `void(unsigned int)` |
| `RecvNotice_ServerSaysMoveItem` | `0x00564000` | `0x164000` | thiscall | `void(uint,uint,uint,uint,uint,int,uint,uint)` |
| `RecvNotice_SetSelectedItem` | `0x00561490` | `0x161490` | thiscall | `void(unsigned int, unsigned int)` |
| `OnAction` | `0x00562600` | `0x162600` | thiscall | `bool(InputEvent*)` |
| `AutoSort` | `0x00561710` | `0x161710` | thiscall | `bool(unsigned int, int, int)` |
| `AutoWear` | `0x00560F30` | `0x160F30` | thiscall | `bool(unsigned int, int*, int)` |
| `AutoWearIsLegal` | `0x0055FCB0` | `0x15FCB0` | thiscall | `bool(unsigned int, int*, int)` |
| `AutoWield` | `0x005617D0` | `0x1617D0` | thiscall | `bool(uint, UI_SLOT_SIDE, int, int, int, int)` |
| `AutoWieldIsLegal` | `0x0055FAD0` | `0x15FAD0` | thiscall | `bool(unsigned int, int)` |
| `PlaceInBackpack` | `0x0055E5E0` | `0x15E5E0` | thiscall | `bool(unsigned int, bool)` |
| `SelectNext` | `0x00560710` | `0x160710` | thiscall | `void(bool, bool, UI_SELECTION_TYPE, bool)` |
| `Farther` | `0x0055E550` | `0x15E550` | thiscall | `bool(long double, uint, long double, uint)` |
| `UsingItem` | `0x00563D10` | `0x163D10` | thiscall | `bool(unsigned int, int, int)` |
| `RegisterInputMaps` | `0x0055EAA0` | `0x15EAA0` | thiscall | `void()` |
| `SetTeleportInProgress` | `0x0055E2A0` | `0x15E2A0` | thiscall | `void(bool)` |
| `SetDisplayContractTracker` | `0x0055EB30` | `0x15EB30` | thiscall | `void(CContractTracker)` |
| `UpdateContractTracker` | `0x0055FF00` | `0x15FF00` | thiscall | `void(CContractTracker, int)` |
| `UpdateContractTrackerTable` | `0x0055FE30` | `0x15FE30` | thiscall | `void(CContractTrackerTable*)` |
| `UpdateSpellComponent` | `0x0055F870` | `0x15F870` | thiscall | `ComponentTrackerUpdate(ACCWeenieObject*, int)` |
| `ResetUnblocking` | `0x0055E660` | `0x15E660` | thiscall | `void()` |
| `SendQueryPluginData` | `0x00561670` | `0x161670` | thiscall | `void(unsigned int)` |

---

## CPlayerModule

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

### Struct fields

| # | field | C# type | notes |
|---|---|---|---|
| 1 | `_Interface` | `Interface` | embedded |
| 2 | `PlayerModule` | `PlayerModule` | embedded (large) |
| 3 | `m_bDirty` | `Byte` | bool |
| 4 | `m_timeFirstDirtied` | `Double` | 8-byte |

### Functions (verified only)

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| `__Ctor` | `0x0059B760` | `0x19B760` | thiscall | `void CPlayerModule::CPlayerModule()` |
| `__Dtor` | `0x0059B5E0` | `0x19B5E0` | thiscall | `void ~CPlayerModule()` |
| `OnInitialize` | `0x0059B6A0` | `0x19B6A0` | thiscall | `void()` |

Unverified (DEADBEEF): `OnChanged` (two overloads), `SaveToServer`, `__scaDelDtor`, `QueryInterface`, `IsAutoSaveOption`, `UseTime`.

---

## PlayerModule

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

### Struct fields

| # | field | C# type | notes |
|---|---|---|---|
| 1 | `PackObj` | `PackObj` | embedded base |
| 2 | `shortcuts_` | `ShortCutManager*` | pointer |
| 3-10 | `favorite_spells_0`...`favorite_spells_7` | `PackableList<UInt32>` | 8 spell lists |
| 11 | `desired_comps_` | `PackableHashTable<UInt32,UInt32>*` | pointer |
| 12 | `options_` | `UInt32` | bitmask |
| 13 | `options2_` | `UInt32` | bitmask |
| 14 | `spell_filters_` | `UInt32` | bitmask |
| 15 | `m_pPlayerOptionsData` | `GenericQualitiesData*` | pointer |
| 16 | `m_colGameplayOptions` | `PackObjPropertyCollection` | embedded |
| 17 | `m_TimeStampFormat` | `AC1Legacy.PStringBase<Char>` | embedded |

### Key functions (selected; full set is very large)

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| `__Ctor` | `0x005D6340` | `0x1D6340` | thiscall | `void PlayerModule::PlayerModule()` |
| `Pack` | `0x005D5640` | `0x1D5640` | thiscall | `unsigned int(void**, unsigned int)` |
| `UnPack` | `0x005D5B20` | `0x1D5B20` | thiscall | `int(void**, unsigned int)` |
| `Clear` | `0x005D59F0` | `0x1D59F0` | thiscall | `void()` |
| `GetPackSize` | `0x005D5580` | `0x1D5580` | thiscall | `unsigned int()` |
| `GetOption` | `0x005D4AF0` | `0x1D4AF0` | thiscall | `bool(PlayerOption)` |
| `SetOption(PlayerOption,bool)` | `0x005D4F20` | `0x1D4F20` | thiscall | `void(PlayerOption, bool)` |
| `SetOption(BaseProperty*)` | `0x005D6410` | `0x1D6410` | thiscall | `void(BaseProperty*)` |
| `InqOption` | `0x005D5E20` | `0x1D5E20` | thiscall | `bool(unsigned int, BaseProperty*)` |
| `GetDefaultOptionValue` | `0x005D3A30` | `0x1D3A30` | thiscall | `bool(PlayerOption)` |
| `GetSpellbookFilters` | `0x00401DB0` | `0x001DB0` | thiscall | `unsigned int()` |
| `GetFavoriteSpellsList` | `0x005D39F0` | `0x1D39F0` | thiscall | `PackableList<unsigned int>*(const int)` |
| `AddSpellFavorite` | `0x005D5460` | `0x1D5460` | thiscall | `void(uint, int, int)` |
| `RemoveSpellFavorite` | `0x005D5A60` | `0x1D5A60` | thiscall | `void(uint, int)` |
| `AddShortCut` | `0x005D39A0` | `0x1D39A0` | thiscall | `bool(ShortCutData*)` |
| `RemoveShortCut` | `0x005D39E0` | `0x1D39E0` | thiscall | `void(const int)` |
| `SetDesiredCompLevel` | `0x005D5A90` | `0x1D5A90` | thiscall | `bool(IDClass<_tagDataID,...>, const int)` |
| `GetDesiredCompLevel` | `0x005D5850` | `0x1D5850` | thiscall | `int(IDClass<_tagDataID,...>)` |
| `GetDesiredCompHashStart` | `0x005D5490` | `0x1D5490` | thiscall | iterator |
| `GetDesiredCompHashEnd` | `0x005D54D0` | `0x1D54D0` | thiscall | iterator |
| `ClearDesiredCompList` | `0x005D3A00` | `0x1D3A00` | thiscall | `void()` |
| `InqChatWindowOption` | `0x005D6690` | `0x1D6690` | thiscall | `bool(uint, uint, BaseProperty*)` |
| `SetChatWindowOption` | `0x005D66C0` | `0x1D66C0` | thiscall | `bool(uint, BaseProperty*)` |
| `GetChatOptionStructure` | `0x005D6450` | `0x1D6450` | thiscall | `BaseProperty*(uint)` |
| `SetPackHeader` | `0x005D5520` | `0x1D5520` | thiscall | `void(unsigned int*)` |
| `CoordinatesOnRadar` | `0x005D40C0` | `0x1D40C0` | thiscall | `bool()` |
| `UseMouseTurning` | `0x005D4380` | `0x1D4380` | thiscall | `bool()` |
| `ToggleRun` | `0x005D3DA0` | `0x1D3DA0` | thiscall | `bool()` |

---

## CInvSlotModule

All 24 fields are `CInvSlotInfo*` (4-byte pointer each); offsets are 0, 4, 8, ... 92.

| # | field | slot name |
|---|---|---|
| 0 | `neckSlot` | neck |
| 1 | `leftWristSlot` | left wrist |
| 2 | `leftRingSlot` | left ring |
| 3 | `rightWristSlot` | right wrist |
| 4 | `rightRingSlot` | right ring |
| 5 | `weaponReadySlot` | weapon ready |
| 6 | `ammoReadySlot` | ammo ready |
| 7 | `shieldReadySlot` | shield ready |
| 8 | `clothesPantsSlot` | pants |
| 9 | `clothesShirtSlot` | shirt |
| 10 | `trinketOneSlot` | trinket 1 |
| 11 | `cloakSlot` | cloak |
| 12 | `sigilOneSlot` | sigil 1 |
| 13 | `sigilTwoSlot` | sigil 2 |
| 14 | `sigilThreeSlot` | sigil 3 |
| 15 | `headSlot` | head |
| 16 | `chestSlot` | chest |
| 17 | `abdomenSlot` | abdomen |
| 18 | `upperArmSlot` | upper arm |
| 19 | `lowerArmSlot` | lower arm |
| 20 | `handSlot` | hand |
| 21 | `upperLegSlot` | upper leg |
| 22 | `lowerLegSlot` | lower leg |
| 23 | `footSlot` | foot |

### CInvSlotInfo fields

| offset | field | type |
|---|---|---|
| 0 | `m_itemID` | `UInt32` |
| 4 | `m_invLoc` | `UInt32` |

### CInvSlotModule functions

| function | VA | RVA | conv | notes |
|---|---|---|---|---|
| `__Ctor` | `0x0055E680` | `0x15E680` | thiscall | |
| `Reset` | `0x0055E9C0` | `0x15E9C0` | thiscall | |

---

## Client

Total size annotated as 312 bytes (`EOR = 312Bytes`).

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

### Struct fields

| # | field | C# type | notes |
|---|---|---|---|
| 1 | `a0` | `Interface` | embedded vtable |
| 2 | `ArgumentParser` | `ArgumentParser` | embedded |
| 3 | `CDDDStatusPlugin` | `CDDDStatusPlugin` | embedded |
| 4 | `IInputActionCallback` | `IInputActionCallback` | embedded |
| 5 | `LinkStatusHolder` | `LinkStatusHolder` | embedded |
| 6 | `m_cTurbineRefCount` | `Turbine_RefCount` | embedded |
| 7 | `m_FullOutputText` | `PStringBase<Char>` | embedded |
| 8 | `m_preferencesFile` | `PStringBase<Char>` | embedded |
| 9 | `m_fWindowed` | `Int32` | |
| 10 | `m_fUseMemoryManager` | `Int32` | |
| 11 | `m_fReadOnlyDatFiles` | `Int32` | |
| 12 | `m_account` | `accountID` | embedded |
| 13 | `m_pPrimer` | `PStringBase<Char>` | embedded |
| 14 | `m_LanguageStr` | `PStringBase<Char>` | embedded |
| 15 | `m_hostName` | `PStringBase<Char>` | embedded |
| 16 | `m_noflowqueue` | `Int32` | |
| 17 | `m_port` | `Int32` | server port |
| 18 | `m_clientPort` | `Int32` | |
| 19 | `m_latencyDelay` | `Int32` | |
| 20 | `m_latencyPercent` | `Int32` | |
| 21 | `m_Language` | `Int32` | |
| 22 | `m_worldName` | `PStringBase<UInt16>` | embedded |
| 23 | `m_pDBCache` | `Int32*` | `CLCache*` |
| 24 | `m_ui` | `UIFlow*` | pointer |
| 25 | `m_connected` | `Int32` | |
| 26 | `m_netAuth` | `NetAuthenticator` | embedded |
| 27 | `m_net` | `ClientNet*` | pointer |
| 28 | `m_eventHandler` | `GlobalEventHandler*` | pointer |
| 29 | `m_qualityRegistrar` | `QualityRegistrar*` | pointer |
| 30 | `m_strPreferenceBindInterface` | `PStringBase<Char>` | embedded |
| 31 | `m_bPreferenceComputeUniquePort` | `Int32` | |
| 32 | `m_nPreferenceUserSpecifiedPort` | `UInt32` | |
| 33 | `m_UIQueueManager` | `IQueuedUIEventDeliverer*` | pointer |
| 34 | `pNetAuth_` | `NetAuthenticator*` | pointer |
| 35 | `smartbox_` | `SmartBox*` | pointer -- same SmartBox used by camera |
| 36 | `m_logonEventQueue` | `NIList<NetBlob>*` | pointer |
| 37 | `packControl_` | `PacketController*` | pointer |
| 38 | `netQueues_` | `NIList<NetBlob>**` | pointer |
| 39 | `m_running_check` | `AlreadyRunningCheck` | embedded (1 HANDLE) |

### Client functions

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| `__Ctor` | `0x00412E50` | `0x012E50` | thiscall | `void Client::Client()` |
| `__Dtor` | `0x00412B70` | `0x012B70` | thiscall | `void ~Client()` |
| `__scaDelDtor` | `0x00413040` | `0x013040` | thiscall | `void*(uint)` |
| `Init` | `0x00412180` | `0x012180` | thiscall | `bool(PStringBase<Char>*, Int32 lang, Int32 region)` |
| `Cleanup` | `0x004118D0` | `0x0118D0` | thiscall | `void()` |
| `Connect` | `0x00413180` | `0x013180` | thiscall | `NetError*(NetError*)` |
| `Disconnect` | `0x004115F0` | `0x0115F0` | thiscall | `bool()` |
| `Run` | `0x00411B10` | `0x011B10` | thiscall | `bool()` |
| `UseTime` | `0x00411FA0` | `0x011FA0` | thiscall | `bool()` |
| `InitUI` | `0x004119C0` | `0x0119C0` | thiscall | `bool(PStringBase<Char>*)` |
| `CleanupUI` | `0x004114D0` | `0x0114D0` | thiscall | `void()` |
| `InitNet` | `0x00411E80` | `0x011E80` | thiscall | `bool()` |
| `CleanupNet` | `0x00412060` | `0x012060` | thiscall | `void()` |
| `InitAuth` | `0x004115D0` | `0x0115D0` | thiscall | `bool()` |
| `InitDatabase` | `0x00413070` | `0x013070` | thiscall | `bool(Int32, Int32, bool)` |
| `CleanupDatabase` | `0x00411560` | `0x011560` | thiscall | `void()` |
| `InitPreferences` | `0x00412310` | `0x012310` | thiscall | `bool()` |
| `CleanupPreferences` | `0x004115A0` | `0x0115A0` | thiscall | `void()` |
| `ProcessLogonEventQueue` | `0x00411C20` | `0x011C20` | thiscall | `void()` |
| `GetHostName` | `0x00401DA0` | `0x001DA0` | thiscall | `PStringBase<Char>*()` |
| `SetHostName` | `0x004021E0` | `0x0021E0` | thiscall | `void(PStringBase<Char>*)` |
| `GetWorldName` | `0x00401DD0` | `0x001DD0` | thiscall | `PStringBase<UInt16>*()` |
| `SetWorldName` | `0x00402230` | `0x002230` | thiscall | `void(PStringBase<UInt16>*)` |
| `GetAccountName` | `0x00401D90` | `0x001D90` | thiscall | `accountID*()` |
| `SetAccountName` | `(unverified)` | -- | thiscall | candidate .text:004032B0 |
| `GetLanguage` | `0x00411980` | `0x011980` | thiscall | `Int32()` |
| `SetLanguage` | `0x00411B50` | `0x011B50` | thiscall | `void(PStringBase<Char>*)` |
| `GetNameRuleLanguage` | `0x004116B0` | `0x0116B0` | thiscall | `UInt32()` |
| `AddRef` | `0x00401E60` | `0x001E60` | thiscall | `UInt32()` |
| `Release` | `0x00401E70` | `0x001E70` | thiscall | `UInt32()` |
| `QueryInterface` | `0x00401E00` | `0x001E00` | thiscall | `TResult*(TResult*, Turbine_GUID*, void**)` |
| `IsAlreadyRunning` | `0x004122A0` | `0x0122A0` | thiscall | `bool()` |
| `KeepUIAlive` | `0x00411630` | `0x011630` | thiscall | `void()` |
| `OnDDDEvent` | `0x00411BA0` | `0x011BA0` | thiscall | `void(DDDEvent, UInt32)` |
| `AddDDDStatusPlugin` | `0x00413450` | `0x013450` | thiscall | `bool(CDDDStatusPlugin*)` |
| `RemoveDDDStatusPlugin` | `0x00412AC0` | `0x012AC0` | thiscall | `bool(CDDDStatusPlugin*)` |
| `BuildCommandLineArgs` | `0x00412420` | `0x012420` | thiscall | `void(CommandLineArgList*)` |
| `EvaluateCommandLineArg` | `0x00412850` | `0x012850` | thiscall | `bool(CommandLineArg*, PStringBase<Char>*)` |
| `AppendOutputText` | `0x00412DA0` | `0x012DA0` | thiscall | `void(const Char*, OutputTextType)` |
| `FinishOutputText` | `0x00412A80` | `0x012A80` | thiscall | `void()` |
| `AddNetQueue` | `0x00411AA0` | `0x011AA0` | thiscall | `Int32(Int16 queueID)` |
| `SetPortA` | `0x00401DC0` | `0x001DC0` | thiscall | `void(UInt32 filters)` -- note: C# declares `this` as `PlayerModule*`, likely a binding error |
| `GetCharactersToWrapUsageTo` | `0x004116A0` | `0x0116A0` | thiscall | `Int32()` |
| `GetInstance` | `(unverified)` | -- | cdecl | candidate .text:004114C0 |

---

## gmClient

Extends `Client` with GLS/keymap/password fields.

### Struct fields (additional beyond Client)

| # | field | C# type | notes |
|---|---|---|---|
| 1 | `Client` | `Client` | embedded base |
| 2 | `NoticeHandler` | `NoticeHandler` | embedded |
| 3 | `m_startChar` | `PStringBase<Char>` | char to select on login |
| 4 | `m_createChar` | `PStringBase<Char>` | |
| 5 | `m_strKeymapFile` | `PStringBase<Char>` | |
| 6 | `m_bKeymapLoaded` | `Byte` | bool |
| 7 | `m_strZoneTicket` | `PStringBase<Char>` | |
| 8 | `m_strGLSTicket` | `PStringBase<Char>` | GLS auth ticket |
| 9 | `m_wstrMigrationURL` | `PStringBase<UInt16>` | |
| 10 | `m_strVGPassword` | `PStringBase<Char>` | `-v` password arg |

### gmClient functions

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| `__Ctor` | `0x00402810` | `0x002810` | thiscall | `void gmClient::gmClient()` |
| `__Dtor` | `0x00401C50` | `0x001C50` | thiscall | `void ~gmClient()` |
| `__scaDelDtor` | `0x00402630` | `0x002630` | thiscall | `void*(uint)` |
| `Init` | `0x004049A0` | `0x0049A0` | thiscall | `bool(PStringBase<Char>*, Int32, Int32)` |
| `Cleanup` | `0x00401EC0` | `0x001EC0` | thiscall | `void()` |
| `Connect` | `0x00402000` | `0x002000` | thiscall | `NetError*(NetError*)` |
| `Disconnect` | `0x00401780` | `0x001780` | thiscall | `bool()` |
| `UseTime` | `0x004017C0` | `0x0017C0` | thiscall | `bool()` |
| `InitAuth` | `0x00403270` | `0x003270` | thiscall | `bool()` |
| `InitPreferences` | `0x00403170` | `0x003170` | thiscall | `bool()` |
| `InitKeymap` | `0x00402FE0` | `0x002FE0` | thiscall | `bool(PStringBase<Char>*)` |
| `SetKeyMapFileName` | `0x00402020` | `0x002020` | thiscall | `void(PStringBase<Char>*)` |
| `InitUIPreferences` | `0x004037B0` | `0x0037B0` | thiscall | `void()` |
| `DetachUIPreferences` | `0x004017E0` | `0x0017E0` | thiscall | `void()` |
| `BuildCommandLineArgs` | `0x00402A90` | `0x002A90` | thiscall | `void(CommandLineArgList*)` |
| `EvaluateCommandLineArg` | `0x00402DF0` | `0x002DF0` | thiscall | `bool(CommandLineArg*, PStringBase<Char>*)` |
| `OnCommandLineEvaluationDone` | `0x00402F60` | `0x002F60` | thiscall | `bool()` |
| `OnDDDEvent` | `0x00401790` | `0x001790` | thiscall | `void(DDDEvent, UInt32)` |
| `RecvNotice_WorldName` | `0x00404AE0` | `0x004AE0` | thiscall | `void(AC1Legacy::PStringBase<Char>*)` |
| `GRPCallback_OnFontPreferenceChanged` | `0x00401900` | `0x001900` | cdecl | `void(PStringBase<Char>*)` |

---

## CM_* dispatch namespaces (selected login/world/movement relevant functions)

The CM layer is a set of static namespaces. Functions are cdecl.

### CM_Character -- login events sent to server

| function | VA | RVA | C++ signature |
|---|---|---|---|
| `Event_LoginCompleteNotification` | `0x006A22A0` | `0x2A22A0` | `bool()` |
| `Event_ConfirmationResponse` | `0x006A2030` | `0x2A2030` | `bool(int, uint, int)` |
| `Event_TeleToLifestone` | `0x006A29B0` | `0x2A29B0` | `bool()` |
| `Event_EnterPKLite` | `0x006A2210` | `0x2A2210` | `bool()` |
| `Event_AddShortCut` | `0x006A1CD0` | `0x2A1CD0` | `bool(CShortCutData*)` |
| `Event_RemoveShortCut` | `0x006A25E0` | `0x2A25E0` | `bool(int)` |
| `Event_AddSpellFavorite` | `0x006A1D90` | `0x2A1D90` | `bool(uint, int, int)` |
| `Event_DisplayPlayerConsentList` | `0x006A2180` | `0x2A2180` | `bool()` |
| `Event_RequestPing` | `0x006A27C0` | `0x2A27C0` | `bool()` |
| `Event_QueryBirth` | `0x006A2510` | `0x2A2510` | `bool(uint i_target)` |
| `SendNotice_Ping` | `0x006A35E0` | `0x2A35E0` | `bool()` |
| `SendNotice_LoadChanged` | `0x006A3590` | `0x2A3590` | `bool(float)` |
| `SendNotice_ReloadOptions` | `0x006A3680` | `0x2A3680` | `bool()` |
| `DispatchUI_ConfirmationRequest` | `0x006A3BB0` | `0x2A3BB0` | `uint(UIQueueManager*, void*, uint)` |
| `DispatchUI_StartBarber` | `0x006A2BF0` | `0x2A2BF0` | `uint(UIQueueManager*, void*, uint)` |
| `DispatchUI_QueryAgeResponse` | `0x006A3C60` | `0x2A3C60` | `uint(UIQueueManager*, void*, uint)` |

### ECM_Login -- notices broadcast during login

| function | VA | RVA | C++ signature |
|---|---|---|---|
| `SendNotice_WorldName` | `0x00693A60` | `0x293A60` | `bool(AC1Legacy::PStringBase<char>*)` |
| `SendNotice_CharacterError` | `0x006939E0` | `0x2939E0` | `bool(charError)` |
| `SendNotice_ServerDied` | `0x00693A20` | `0x293A20` | `bool()` |

### ECM_Character -- character state notices

| function | VA | RVA | C++ signature |
|---|---|---|---|
| `SendNotice_CharacterSet` | `0x00693AA0` | `0x293AA0` | `bool(CharacterSet*)` |
| `SendNotice_PlayerObjDescChanged` | `0x00693AE0` | `0x293AE0` | `bool()` |

### CM_UI -- UI notices (login/world state relevant)

| function | VA | RVA | C++ signature |
|---|---|---|---|
| `SendNotice_PlayerDescReceived` | `0x0047A200` | `0x07A200` | `bool(CACQualities*, CPlayerModule*)` |
| `SendNotice_EndCharacterSession` | `0x00479F40` | `0x079F40` | `bool(int i_confirm)` |
| `SendNotice_LoadUI` | `0x0047A110` | `0x07A110` | `bool(PStringBase<char>*)` |
| `SendNotice_SaveUI` | `0x0047A300` | `0x07A300` | `bool(PStringBase<char>*)` |
| `SendNotice_PlayerOptionChanged` | `0x0047A260` | `0x07A260` | `bool(PlayerOption)` |
| `SendNotice_SetPanelVisibility` | `0x0047A4A0` | `0x07A4A0` | `bool(uint, bool)` |

### CM_Login -- world entry

| function | VA | RVA | C++ signature |
|---|---|---|---|
| `SendNotice_BeginEnterWorld` | `0x006AE770` | `0x2AE770` | `bool()` |
| `DispatchUI_WorldInfo` | `0x006AE7C0` | `0x2AE7C0` | `uint(UIQueueManager*, void*, uint)` |

### CM_Movement -- input write-back events

| function | VA | RVA | C++ signature |
|---|---|---|---|
| `Event_DoMovementCommand` | `0x006B07F0` | `0x2B07F0` | `bool(uint motion, float speed, HoldKey)` |
| `Event_StopMovementCommand` | `0x006B0B90` | `0x2B0B90` | `bool(uint motion, HoldKey)` |
| `Event_MoveToState` | `0x006B0AD0` | `0x2B0AD0` | `bool(MoveToStatePack*)` |
| `Event_Jump` | `0x006B0940` | `0x2B0940` | `bool(JumpPack*)` |
| `Event_Jump_NonAutonomous` | `0x006B0A00` | `0x2B0A00` | `bool(float extent)` |
| `Event_TurnToEvent` | `0x006B0CA0` | `0x2B0CA0` | `bool(TurnToEventPack*)` |
| `Event_AutonomousPosition` | `0x006B0660` | `0x2B0660` | `bool(AutonomousPositionPack*)` |
| `Event_AutonomyLevel` | `0x006B0720` | `0x2B0720` | `bool(uint)` |

### CM_Physics -- SmartBox dispatch (world object events)

| function | VA | RVA | C++ signature |
|---|---|---|---|
| `DispatchSB_CreateObject` | `0x006AD830` | `0x2AD830` | `NetBlobProcessedStatus(SmartBox*, NetBlob*)` |
| `DispatchSB_CreatePlayer` | `0x006AD950` | `0x2AD950` | `NetBlobProcessedStatus(SmartBox*, NetBlob*)` |
| `DispatchSB_UpdateObject` | `0x006AD710` | `0x2AD710` | `NetBlobProcessedStatus(SmartBox*, NetBlob*)` |
| `DispatchSB_DeleteObject` | `0x006AD600` | `0x2AD600` | `NetBlobProcessedStatus(SmartBox*, NetBlob*)` |
| `DispatchSB_PlayerTeleport` | `0x006AD690` | `0x2AD690` | `NetBlobProcessedStatus(SmartBox*, NetBlob*)` |
| `DispatchSB_ObjDescEvent` | `0x006AD980` | `0x2AD980` | `NetBlobProcessedStatus(SmartBox*, NetBlob*)` |
| `DispatchSB_VectorUpdate` | `0x006ADC80` | `0x2ADC80` | `NetBlobProcessedStatus(SmartBox*, NetBlob*)` |
| `DispatchSB_SetState` | `0x006ADBE0` | `0x2ADBE0` | `NetBlobProcessedStatus(SmartBox*, NetBlob*)` |
| `DispatchSB_ParentEvent` | `0x006ADA50` | `0x2ADA50` | `NetBlobProcessedStatus(SmartBox*, NetBlob*)` |
| `DispatchSB_PickupEvent` | `0x006ADB10` | `0x2ADB10` | `NetBlobProcessedStatus(SmartBox*, NetBlob*)` |
| `DispatchSB_SoundEvent` | `0x006AD6C0` | `0x2AD6C0` | `NetBlobProcessedStatus(SmartBox*, NetBlob*)` |
| `DispatchSB_PlayScriptID` | `0x006ADBA0` | `0x2ADBA0` | `NetBlobProcessedStatus(SmartBox*, NetBlob*)` |
| `DispatchSB_PlayScriptType` | `0x006AD640` | `0x2AD640` | `NetBlobProcessedStatus(SmartBox*, NetBlob*)` |

---

## Notes / gotchas

- **Player ID resolution path:** `CPlayerSystem::s_pPlayerSystem` (global `**` at RVA `0x47119C`) -> dereference once -> `CPlayerSystem*` -> `+playerID` field (offset is non-trivial: sum of all preceding embedded structs; do not hard-code without confirming via `bridge/src/present_hook.h` which already reads it at `+0x488` from `CPlayerSystem`).
- **`Handle_Character__EnterGame_ServerReady`** has two candidate .text addresses (0x0055E4F0 and 0x0055F210) and both bindings are DEADBEEF; do not call until verified.
- **`Client::GetInstance`** (candidate 0x004114C0) is DEADBEEF; use `Client::m_instance` global directly.
- **`Client::SetPortA`** is declared with `this` as `PlayerModule*` in the C# binding -- this is almost certainly a binding-generator error; the mangled name confirms it belongs to `Client`.
- **`gmClient::m_strVGPassword`** holds the `-v` password argument (not `-glsticketdirect`) -- consistent with `CLAUDE.md` launch notes.
- **CM_Movement** functions are the correct write-back path for Phase 6 input injection -- prefer over injecting raw OS input. `Event_DoMovementCommand` / `Event_StopMovementCommand` cover run/walk/turn; `Event_Jump` for jumps; `Event_MoveToState` for full locomotion state blobs.
- **CM_Physics DispatchSB_*** functions receive `(SmartBox*, NetBlob*)` -- these are the handlers that drive the world state on frame receipt, complementing the bridge's `EndScene`-based read loop.
- **`Client::smartbox_`** field in the `Client` struct is the same `SmartBox*` the camera code reads from (`SmartBox.viewer` at RVA `0x43DA58`).
