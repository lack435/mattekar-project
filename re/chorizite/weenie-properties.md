# Weenie Properties -- ACCWeenieObject / WeenieObject / SType Enums

Scope: ACCWeenieObject, CWeenieObject, CACQualities, CBaseQualities, Attribute/Skill/Body structs, and the full SType property-system enumerations (STypeInt/Bool/Float/String/DID/IID/Int64/Attribute/Skill/Position).

Source: `Chorizite.NativeClientBootstrapper/AcClient/Weenie.cs` ; `Chorizite.NativeClientBootstrapper/AcClient/STypes.cs` ; `Chorizite.NativeClientBootstrapper/AcClient/_Todo.cs`

---

## Structs

### CWeenieObject

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | C++ type / notes |
|---|-------|---------|------------------|
| 0 | a0 | LongHashData | base struct (LongHashData) |
| 1 | a1 | NoticeRegistrar | base struct |
| 2 | update_time | Double | double |
| 3 | netblob_list | NIList\<NetBlob\>* | pointer |
| 4 | blobOrdering | TSRecv | embedded struct |

#### CWeenieObject -- Functions

| function | VA | RVA | conv | C++ signature |
|----------|-----|-----|------|---------------|
| queue_netblob(NetBlob*) | 0x00509F50 | 0x109F50 | thiscall | void CWeenieObject::queue_netblob(NetBlob*) |
| queue_netblob(UInt32,NetBlob*) | 0x00509F00 | 0x109F00 | thiscall | void CWeenieObject::queue_netblob(unsigned int, NetBlob*) |
| process_netblobs | 0x00509FD0 | 0x109FD0 | thiscall | void CWeenieObject::process_netblobs() |
| ObjectBeingDeleted | 0x0050A0B0 | 0x10A0B0 | thiscall | void CWeenieObject::ObjectBeingDeleted() |
| fIsNextBlob | 0x00509F30 | 0x109F30 | thiscall | int CWeenieObject::fIsNextBlob(unsigned int, NetBlob*, NetBlob**) |

#### CWeenieObject -- Globals

| name | VA | RVA | type |
|------|-----|-----|------|
| objMaint | 0x00842B98 | 0x442B98 | CObjectMaint** |

---

### ACCWeenieObject

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | C++ type / notes |
|---|-------|---------|------------------|
| 0 | a0 | CWeenieObject | base class (embedded) |
| 1 | objInventory | CObjectInventory* | pointer |
| 2 | valid | int | |
| 3 | awaitingAuthentication | int | |
| 4 | markedForDeletion | int | |
| 5 | movedWhileMarkedForDeletion | int | |
| 6 | beingRemoved | int | |
| 7 | current_state | PositionState | embedded struct |
| 8 | selected | int | |
| 9 | waiting | int | |
| 10 | sellState | int | |
| 11 | tradeState | int | |
| 12 | shortcutNum | int | |
| 13 | m_bShortcutGhosted | Byte | bool |
| 14 | preRemoveContainerID | UInt32 | |
| 15 | preRemoveWielderID | UInt32 | |
| 16 | preRemoveLocation | UInt32 | |
| 17 | preRemoveContainerPlace | UInt32 | |
| 18 | _phys_obj | CPhysicsObj* | pointer |
| 19 | pwd | PublicWeenieDesc | embedded struct |
| 20 | _stamper | ACWTimeStamper* | pointer |
| 21 | m_pQualities | PlayerDesc* | pointer -- quality/stat system root |

#### ACCWeenieObject -- Functions

| function | VA | RVA | conv | C++ signature |
|----------|-----|-----|------|---------------|
| __Ctor(UInt32 iid) | 0x0058D5C0 | 0x18D5C0 | thiscall | ACCWeenieObject::ACCWeenieObject(unsigned int iid) |
| SetSelectedObjectID | 0x0058D1C0 | 0x18D1C0 | cdecl | void SetSelectedObjectID(unsigned int) |
| SetPreviousSelectedObject | 0x0058D1B0 | 0x18D1B0 | cdecl | void SetPreviousSelectedObject(unsigned int) |
| SetSelectedObject | 0x0058D110 | 0x18D110 | cdecl | void SetSelectedObject(unsigned int, int reselect) |
| IsPlayerReadyToMakeInventoryRequest | 0x0058DE80 | 0x18DE80 | cdecl | int IsPlayerReadyToMakeInventoryRequest(int quiet) |
| ObjectsInRange | 0x0058CFD0 | 0x18CFD0 | cdecl | int ObjectsInRange(unsigned int, unsigned int, long double, bool, bool) |
| RecordRequest | 0x0058D050 | 0x18D050 | cdecl | void RecordRequest(unsigned int, InventoryRequest) |
| RecordResponse | 0x0058D8E0 | 0x18D8E0 | cdecl | void RecordResponse(unsigned int) |
| HasCorpseBeenOpened | 0x0058E9A0 | 0x18E9A0 | cdecl | int HasCorpseBeenOpened(unsigned int) |
| SetCorpseDeleted | 0x0058F4F0 | 0x18F4F0 | cdecl | void SetCorpseDeleted(unsigned int) |
| SetCorpseOpened | 0x0058F4A0 | 0x18F4A0 | cdecl | void SetCorpseOpened(unsigned int) |
| GetObjectName(static) | 0x0058F840 | 0x18F840 | cdecl | char* GetObjectName(ACCWeenieObject*, unsigned int, NameType, int) |
| GetObjectNameWide(static) | 0x0058F8E0 | 0x18F8E0 | cdecl | PStringBase\<unsigned short\>* GetObjectNameWide(...) |
| IsCreature | 0x0058D220 | 0x18D220 | thiscall | int IsCreature() |
| IsPlayer | 0x0058D6C0 | 0x18D6C0 | thiscall | int IsPlayer() |
| IsThePlayer | 0x0058D200 | 0x18D200 | thiscall | int IsThePlayer() |
| IsCorpse | 0x0058D710 | 0x18D710 | thiscall | int IsCorpse() |
| IsContainer | 0x004A48A0 | 0x0A48A0 | thiscall | int IsContainer() |
| IsHook | 0x0058D490 | 0x18D490 | thiscall | int IsHook() |
| IsStorage | 0x0058DA10 | 0x18DA10 | thiscall | int IsStorage() |
| IsImpenetrable | 0x0058D6F0 | 0x18D6F0 | thiscall | int IsImpenetrable() |
| IsPK | 0x0058D6E0 | 0x18D6E0 | thiscall | int IsPK() |
| IsPKLite | 0x0058D6D0 | 0x18D6D0 | thiscall | int IsPKLite() |
| IsPlayerKiller | 0x0058D740 | 0x18D740 | thiscall | int IsPlayerKiller() |
| IsAllegianceMember | 0x0058D460 | 0x18D460 | thiscall | int IsAllegianceMember(ACCWeenieObject*) |
| IsOwnedByPlayer | 0x0058DF90 | 0x18DF90 | thiscall | int IsOwnedByPlayer() |
| IsOwnedByObject | 0x0058DCE0 | 0x18DCE0 | thiscall | int IsOwnedByObject(unsigned int) |
| IsOwnedByTrader | 0x0058DC80 | 0x18DC80 | thiscall | int IsOwnedByTrader(unsigned int) |
| IsComponentPack | 0x00589230 | 0x189230 | thiscall | int IsComponentPack() |
| InqType | 0x0058D700 | 0x18D700 | thiscall | ITEM_TYPE InqType() |
| SetType | 0x0058ECF0 | 0x18ECF0 | thiscall | void SetType(ITEM_TYPE) |
| SetEffects | 0x0058ED30 | 0x18ED30 | thiscall | void SetEffects(unsigned int) |
| SetUseability | 0x0058ED10 | 0x18ED10 | thiscall | void SetUseability(ITEM_USEABLE) |
| SetMaxStructure | 0x0058D0D0 | 0x18D0D0 | thiscall | void SetMaxStructure(unsigned int) |
| SetStructure | 0x0058D0B0 | 0x18D0B0 | thiscall | void SetStructure(unsigned int) |
| SetStackSize | 0x0058D0F0 | 0x18D0F0 | thiscall | void SetStackSize(unsigned int) |
| SetOpenable | 0x0058CAD0 | 0x18CAD0 | thiscall | void SetOpenable(int) |
| SetInscribable | 0x0058CB30 | 0x18CB30 | thiscall | void SetInscribable(int) |
| SetStuck | 0x0058CB00 | 0x18CB00 | thiscall | void SetStuck(int) |
| SetHiddenAdmin | 0x0058CB60 | 0x18CB60 | thiscall | void SetHiddenAdmin(int) |
| SetUIHidden | 0x0058CB90 | 0x18CB90 | thiscall | void SetUIHidden(int) |
| SetCellBarrierImmune | 0x0058CBC0 | 0x18CBC0 | thiscall | void SetCellBarrierImmune(int) |
| SetWaitingState | 0x0058CF00 | 0x18CF00 | thiscall | void SetWaitingState(int) |
| SetTradeState | 0x0058CF70 | 0x18CF70 | thiscall | void SetTradeState(int) |
| SetSellState | 0x0058CFA0 | 0x18CFA0 | thiscall | void SetSellState(int) |
| SetShortcutNum | 0x0058CF30 | 0x18CF30 | thiscall | void SetShortcutNum(int, bool) |
| SetParentedState | 0x0058CC40 | 0x18CC40 | thiscall | void SetParentedState(int) |
| SetPlayerWieldLocation | 0x0058E6F0 | 0x18E6F0 | thiscall | void SetPlayerWieldLocation(unsigned int) |
| SetRestrictions | 0x00586720 | 0x186720 | thiscall | void SetRestrictions(RestrictionDB*) |
| DeclareValid | 0x0058F170 | 0x18F170 | thiscall | void DeclareValid() |
| ResetPlayerDesc | 0x0058CBF0 | 0x18CBF0 | thiscall | void ResetPlayerDesc() |
| SetupStamper | 0x0058D410 | 0x18D410 | thiscall | int SetupStamper() |
| CanJump | 0x0058D230 | 0x18D230 | thiscall | bool CanJump(float) |
| JumpStaminaCost | 0x0058D270 | 0x18D270 | thiscall | bool JumpStaminaCost(float, int*) |
| InqJumpVelocity | 0x0058D350 | 0x18D350 | thiscall | bool InqJumpVelocity(float, float*) |
| InqRunRate | 0x0058D390 | 0x18D390 | thiscall | bool InqRunRate(float*) |
| InqMaxRunRate | 0x0058D3D0 | 0x18D3D0 | thiscall | bool InqMaxRunRate(float*) |
| InqIconID | 0x0058D730 | 0x18D730 | thiscall | IDClass* InqIconID(IDClass* result) |
| InqShowableOnRadar | 0x0058D080 | 0x18D080 | thiscall | int InqShowableOnRadar(Vector3*) |
| InqCollisionProfile | 0x0058D910 | 0x18D910 | thiscall | int InqCollisionProfile(ObjCollisionProfile*) |
| BlocksUseOfShield | 0x0055E100 | 0x15E100 | thiscall | int BlocksUseOfShield() |
| CanBypassMoveRestrictions | 0x0058D330 | 0x18D330 | thiscall | int CanBypassMoveRestrictions() |
| CanMoveInto | 0x0058E870 | 0x18E870 | thiscall | int CanMoveInto(CWeenieObject*) |
| DoCollision | 0x0058D1D0 | 0x18D1D0 | thiscall | int DoCollision(EnvCollisionProfile*) |
| GetNumContainedItems | 0x0058CCE0 | 0x18CCE0 | thiscall | int GetNumContainedItems() |
| GetNumEmptyItemSlots | 0x0058CD00 | 0x18CD00 | thiscall | int GetNumEmptyItemSlots() |
| GetNumContainedContainers | 0x0058CCF0 | 0x18CCF0 | thiscall | int GetNumContainedContainers() |
| GetNumEmitters | 0x0058D2D0 | 0x18D2D0 | thiscall | unsigned int GetNumEmitters() |
| GetContainedItemsList | 0x0058CD20 | 0x18CD20 | thiscall | IDList* GetContainedItemsList() |
| GetContainedContainersList | 0x0058CD30 | 0x18CD30 | thiscall | IDList* GetContainedContainersList() |
| GetExhaustiveContainedItemsList | 0x0058CD40 | 0x18CD40 | thiscall | IDList* GetExhaustiveContainedItemsList(IDList*) |
| GetInvPlacementList | 0x0058CE20 | 0x18CE20 | thiscall | PackableList\<InventoryPlacement\>* GetInvPlacementList() |
| GetLocationOnObject | 0x0058DC00 | 0x18DC00 | thiscall | unsigned int GetLocationOnObject(unsigned int) |
| GetObjectAtLocation | 0x0058DC30 | 0x18DC30 | thiscall | unsigned int GetObjectAtLocation(unsigned int, unsigned int) |
| GetPlaceInItemsList | 0x0058CEC0 | 0x18CEC0 | thiscall | int GetPlaceInItemsList(unsigned int) |
| GetPlaceInContainersList | 0x0058CEE0 | 0x18CEE0 | thiscall | int GetPlaceInContainersList(unsigned int) |
| GetPlaceInContainersList | 0x0058CEE0 | 0x18CEE0 | thiscall | int GetPlaceInContainersList(unsigned int) |
| GetGlobalVelocity | 0x0058D2F0 | 0x18D2F0 | thiscall | int GetGlobalVelocity(Vector3*) |
| GetHousePayment | 0x0058DDB0 | 0x18DDB0 | thiscall | int GetHousePayment() |
| GetIcon | 0x0058F480 | 0x18F480 | thiscall | Graphic* GetIcon() |
| GetDragIcon | 0x0058F490 | 0x18F490 | thiscall | Graphic* GetDragIcon() |
| GetIconData | 0x0058EC60 | 0x18EC60 | thiscall | IconData* GetIconData() |
| GetObjectName(instance) | 0x0058F510 | 0x18F510 | thiscall | char* GetObjectName(NameType, int) |
| GetObjectNameWide(instance) | 0x0058F8B0 | 0x18F8B0 | thiscall | PStringBase\<unsigned short\>* GetObjectNameWide(PStringBase*, NameType, int) |
| PlayScript | 0x0058D2B0 | 0x18D2B0 | thiscall | int PlayScript(PScriptType, float) |
| AllContainedObjectsExist | 0x0058CE30 | 0x18CE30 | thiscall | int AllContainedObjectsExist() |
| MagicPackIsOwned | 0x0058D9B0 | 0x18D9B0 | thiscall | int MagicPackIsOwned(IDClass wcidEssence) |
| DeterminePositionState | 0x0058CCA0 | 0x18CCA0 | thiscall | void DeterminePositionState() |
| AddContent | 0x0058DB10 | 0x18DB10 | thiscall | void AddContent(ACCWeenieObject*, int place) |
| RemoveContent | 0x0058DBA0 | 0x18DBA0 | thiscall | void RemoveContent(ACCWeenieObject*) |
| AddContentsToDestructionQueue | 0x0058D7D0 | 0x18D7D0 | thiscall | void AddContentsToDestructionQueue() |
| RemoveContentsFromDestructionQueue | 0x0058D850 | 0x18D850 | thiscall | void RemoveContentsFromDestructionQueue() |
| UpdateHouseRestrictionTS | 0x0058D980 | 0x18D980 | thiscall | int UpdateHouseRestrictionTS(char ts) |
| ServerSaysMoveItem | 0x0058E9E0 | 0x18E9E0 | thiscall | void ServerSaysMoveItem(unsigned int, int, unsigned int, unsigned int, int) |
| ServerSaysContainID | 0x0058CC70 | 0x18CC70 | thiscall | void ServerSaysContainID(unsigned int, int, int) |
| ServerSaysSetStackSize | 0x0058DA70 | 0x18DA70 | thiscall | void ServerSaysSetStackSize(int, unsigned int) |
| ServerSaysAttemptFailed | 0x0058F910 | 0x18F910 | thiscall | void ServerSaysAttemptFailed(unsigned int, int) |
| OnStatUpdated(UInt32,UInt32) | 0x0058F050 | 0x18F050 | thiscall | void OnStatUpdated(unsigned int stype, unsigned int id) |
| OnStatUpdated(UInt32,int) | 0x0058ED50 | 0x18ED50 | thiscall | void OnStatUpdated(unsigned int stype, int val) |
| IconDataChanged | 0x0058EC00 | 0x18EC00 | thiscall | void IconDataChanged() |
| ObjectBeingDeleted | 0x0058F300 | 0x18F300 | thiscall | void ObjectBeingDeleted() |
| Remove | 0x0058EB50 | 0x18EB50 | thiscall | void Remove() |
| UIAttemptWield | 0x0058E3C0 | 0x18E3C0 | thiscall | void UIAttemptWield(unsigned int loc) |
| UIAttemptGive | 0x0058E450 | 0x18E450 | thiscall | void UIAttemptGive(unsigned int targetID, unsigned int amount) |
| UIAttemptMerge | 0x0058E5A0 | 0x18E5A0 | thiscall | void UIAttemptMerge(unsigned int mergeToItem, int amount) |
| UIAttemptPutInContainer | 0x0058E4B0 | 0x18E4B0 | thiscall | void UIAttemptPutInContainer(unsigned int container, int place) |
| UIAttemptPutIn3D | 0x0058E530 | 0x18E530 | thiscall | void UIAttemptPutIn3D() |
| UIAttemptSplitTo3D | 0x0058E680 | 0x18E680 | thiscall | void UIAttemptSplitTo3D(int amount) |
| UIAttemptSplitToContainer | 0x0058E600 | 0x18E600 | thiscall | void UIAttemptSplitToContainer(unsigned int, int, int) |

#### ACCWeenieObject -- Globals

| name | VA | RVA | type |
|------|-----|-----|------|
| splitTime | 0x00871EC8 | 0x471EC8 | Double* |
| prevRequestTime | 0x00871ED8 | 0x471ED8 | Double* |
| splitClassID | 0x00871F88 | 0x471F88 | IDClass\<_tagDataID,32,0\>* |
| iconDataTable | 0x008216CC | 0x4216CC | LongHash\<IconData\>* |
| selectedID | 0x00871E54 | 0x471E54 | UInt32* |
| nameString | 0x00871E60 | 0x471E60 | char[100] |
| splitStackSize | 0x00871EC4 | 0x471EC4 | UInt32* |
| prevRequest | 0x00871ED0 | 0x471ED0 | InventoryRequest* |
| m_openedCorpses | 0x008216E8 | 0x4216E8 | HashSet\<UInt32\>* |
| prevSelectedID | 0x00871E58 | 0x471E58 | UInt32* |
| prevSelectedValidID | 0x00871E5C | 0x471E5C | UInt32* |
| prevRequestObjectID | 0x00871ED4 | 0x471ED4 | UInt32* |
| attackInProgress | 0x00871EE0 | 0x471EE0 | int* |

---

### PlayerDesc

Single embedded base struct; see CACQualities for all substance.

| # | field | C# type | notes |
|---|-------|---------|-------|
| 0 | a0 | CACQualities | entire quality system |

#### PlayerDesc -- Functions

| function | VA | RVA | conv | C++ signature |
|----------|-----|-----|------|---------------|
| __Ctor | 0x00594620 | 0x194620 | thiscall | PlayerDesc::PlayerDesc() |
| Cleanup | 0x00594710 | 0x194710 | thiscall | void PlayerDesc::Cleanup() |
| PlayerIsPSR | 0x00593E30 | 0x193E30 | thiscall | bool PlayerDesc::PlayerIsPSR() |
| PlayerIsPSRLead | 0x00593DE0 | 0x193DE0 | thiscall | bool PlayerDesc::PlayerIsPSRLead() |
| QueryInterface | 0x00593F20 | 0x193F20 | thiscall | TResult* PlayerDesc::QueryInterface(TResult*, Turbine_GUID*, void**) |

---

### CACQualities

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | notes |
|---|-------|---------|-------|
| 0 | a0 | SerializeUsingPackDBObj | base |
| 1 | a1 | CBaseQualities | core stat tables (vtable + 8 hash ptrs) |
| 2 | _attribCache | AttributeCache* | Strength/End/Quick/Coord/Focus/Self + Health/Stamina/Mana |
| 3 | _skillStatsTable | PackableHashTable\<UInt32,Skill\>* | skill values keyed by STypeSkill |
| 4 | _body | Body* | body-part combat data |
| 5 | _spell_book | CSpellBook* | |
| 6 | _enchantment_reg | CEnchantmentRegistry* | |
| 7 | _event_filter | EventFilter* | |
| 8 | _emote_table | CEmoteTable* | |
| 9 | _create_list | PackableList\<CreationProfile\>* | |
| 10 | _pageDataList | PageDataList* | |
| 11 | _generator_table | GeneratorTable* | |
| 12 | _generator_registry | GeneratorRegistry* | |
| 13 | _generator_queue | GeneratorQueue* | |

#### CACQualities -- Functions (key query/set methods)

| function | VA | RVA | conv | C++ signature |
|----------|-----|-----|------|---------------|
| __Ctor(UInt32 wcid) | 0x00593E70 | 0x193E70 | thiscall | CACQualities::CACQualities(IDClass wcid) |
| InqAttribute(stype,UInt32*,int raw) | 0x00592700 | 0x192700 | thiscall | int InqAttribute(unsigned int, unsigned int*, int) |
| InqAttribute(stype,Attribute*) | 0x005926D0 | 0x1926D0 | thiscall | int InqAttribute(unsigned int, Attribute*) |
| InqAttribute2nd(stype,UInt32*,int) | 0x00592D20 | 0x192D20 | thiscall | int InqAttribute2nd(unsigned int, unsigned int*, int) |
| InqAttribute2nd(stype,SecondaryAttribute*) | 0x005927F0 | 0x1927F0 | thiscall | int InqAttribute2nd(unsigned int, SecondaryAttribute*) |
| InqAttribute2ndBaseLevel | 0x00592A20 | 0x192A20 | thiscall | int InqAttribute2ndBaseLevel(unsigned int, unsigned int*, int) |
| InqSkill(stype,int*,int raw) | 0x00593380 | 0x193380 | thiscall | int InqSkill(unsigned int, int*, int) |
| InqSkill(stype,Skill*) | 0x00592AF0 | 0x192AF0 | thiscall | int InqSkill(unsigned int, Skill*) |
| InqSkillAdvancementClass | 0x00592B70 | 0x192B70 | thiscall | int InqSkillAdvancementClass(unsigned int, SKILL_ADVANCEMENT_CLASS*) |
| InqSkillBaseLevel | 0x00592E60 | 0x192E60 | thiscall | int InqSkillBaseLevel(unsigned int, int*, int) |
| InqSkillLevel | 0x00592B40 | 0x192B40 | thiscall | int InqSkillLevel(unsigned int, int*) |
| SetAttribute(stype,Attribute*) | 0x00592750 | 0x192750 | thiscall | int SetAttribute(unsigned int, Attribute*) |
| SetAttribute(stype,UInt32) | 0x005927A0 | 0x1927A0 | thiscall | int SetAttribute(unsigned int, unsigned int) |
| SetAttribute2nd(stype,SecondaryAttribute*) | 0x00593250 | 0x193250 | thiscall | int SetAttribute2nd(unsigned int, SecondaryAttribute*) |
| SetAttribute2nd(stype,UInt32) | 0x00593AF0 | 0x193AF0 | thiscall | int SetAttribute2nd(unsigned int, unsigned int) |
| SetSkill | 0x00592F60 | 0x192F60 | thiscall | int SetSkill(unsigned int, Skill*) |
| SetSkillAdvancementClass | 0x00593150 | 0x193150 | thiscall | int SetSkillAdvancementClass(unsigned int, SKILL_ADVANCEMENT_CLASS) |
| SetSkillLevel | 0x00593060 | 0x193060 | thiscall | int SetSkillLevel(unsigned int, unsigned int) |
| EnchantAttribute | 0x0058FEA0 | 0x18FEA0 | thiscall | int EnchantAttribute(unsigned int, unsigned int*) |
| EnchantAttribute2nd | 0x0058FEC0 | 0x18FEC0 | thiscall | int EnchantAttribute2nd(unsigned int, unsigned int*) |
| EnchantFloat | 0x0058FF20 | 0x18FF20 | thiscall | int EnchantFloat(unsigned int, long double*) |
| EnchantInt | 0x0058FF00 | 0x18FF00 | thiscall | int EnchantInt(unsigned int, int*, int allow_negative) |
| EnchantSkill | 0x0058FEE0 | 0x18FEE0 | thiscall | int EnchantSkill(unsigned int, int*) |
| GetFloatEnchantmentDetails | 0x0058FF40 | 0x18FF40 | thiscall | int GetFloatEnchantmentDetails(unsigned int, EnchantedQualityDetails*) |
| GetVitaeValue | 0x0058FE80 | 0x18FE80 | thiscall | float GetVitaeValue() |
| InqVitae | 0x0058FE60 | 0x18FE60 | thiscall | int InqVitae(Enchantment*) |
| GetEnchantmentsInEffect | 0x0058FD80 | 0x18FD80 | thiscall | int GetEnchantmentsInEffect(PackableList\<Enchantment\>*) |
| IsEnchanted | 0x0058FD40 | 0x18FD40 | thiscall | int IsEnchanted(unsigned int spell) |
| IsSpellKnown | 0x0058FCF0 | 0x18FCF0 | thiscall | int IsSpellKnown(unsigned int spell) |
| AddSpell | 0x00590050 | 0x190050 | thiscall | int AddSpell(unsigned int) |
| RemoveSpell | 0x005900B0 | 0x1900B0 | thiscall | int RemoveSpell(unsigned int) |
| HasSpellBook | 0x0058FCE0 | 0x18FCE0 | thiscall | int HasSpellBook() |
| HasEnchantmentRegistry | 0x0058FD30 | 0x18FD30 | thiscall | int HasEnchantmentRegistry() |
| PurgeEnchantments | 0x0058FD60 | 0x18FD60 | thiscall | int PurgeEnchantments() |
| PurgeBadEnchantments | 0x0058FD70 | 0x18FD70 | thiscall | int PurgeBadEnchantments() |
| RemoveEnchantment | 0x0058FDA0 | 0x18FDA0 | thiscall | int RemoveEnchantment(unsigned int eid) |
| RemoveEnchantments | 0x0058FDC0 | 0x18FDC0 | thiscall | int RemoveEnchantments(PackableList\<unsigned long\>*) |
| UpdateEnchantment | 0x0058FDE0 | 0x18FDE0 | thiscall | int UpdateEnchantment(Enchantment*) |
| UpdateEnchantments | 0x0058FE20 | 0x18FE20 | thiscall | int UpdateEnchantments(PackableList\<Enchantment\>*) |
| BoundsCheck | 0x00592E00 | 0x192E00 | thiscall | int BoundsCheck(unsigned int, int*, unsigned int*) |
| CanJump | 0x00592850 | 0x192850 | thiscall | int CanJump(float) |
| JumpStaminaCost | 0x00592890 | 0x192890 | thiscall | int JumpStaminaCost(float, int*) |
| InqJumpVelocity | 0x00593740 | 0x193740 | thiscall | int InqJumpVelocity(float, float*) |
| InqRunRate | 0x00593570 | 0x193570 | thiscall | int InqRunRate(float*) |
| InqMaxRunRate | 0x00592820 | 0x192820 | thiscall | int InqMaxRunRate(float*) |
| InqLoad | 0x0058FF60 | 0x18FF60 | thiscall | int InqLoad(float*) |
| InqPluralNameString | 0x00590680 | 0x190680 | thiscall | int InqPluralNameString(PStringBase\<char\>*) |
| Pack | 0x00594020 | 0x194020 | thiscall | unsigned int Pack(void**, unsigned int) |
| UnPack | 0x005941D0 | 0x1941D0 | thiscall | int UnPack(void**, unsigned int) |
| GetPackSize | 0x00593CC0 | 0x193CC0 | thiscall | unsigned int GetPackSize() |
| Clear | 0x00593B10 | 0x193B10 | thiscall | void Clear() |
| Allocate | 0x00593FE0 | 0x193FE0 | thiscall | DBObj* Allocate() |
| Allocator | 0x00593FF0 | 0x193FF0 | cdecl | DBObj* Allocator() |

---

### CBaseQualities

The low-level stat storage; lives inside CACQualities.a1.

| # | field | C# type | notes |
|---|-------|---------|-------|
| 0 | vfptr | CBaseQualities.Vtbl* | vtable |
| 1 | _weenie_type | UInt32 | WeenieType enum value |
| 2 | _intStatsTable | PackableHashTable\<UInt32,UInt32\>* | STypeInt -> int |
| 3 | _int64StatsTable | PackableHashTable\<UInt32,Int64\>* | STypeInt64 -> int64 |
| 4 | _boolStatsTable | PackableHashTable\<UInt32,bool\>* | STypeBool -> bool |
| 5 | _floatStatsTable | PackableHashTable\<UInt32,Double\>* | STypeFloat -> double |
| 6 | _strStatsTable | PackableHashTable\<UInt32,PStringBase\<char\>\>* | STypeString -> string |
| 7 | _didStatsTable | PackableHashTable\<UInt32,UInt32\>* | STypeDID -> DataID |
| 8 | _iidStatsTable | PackableHashTable\<UInt32,UInt32\>* | STypeIID -> InstanceID |
| 9 | _posStatsTable | PackableHashTable\<UInt32,Position\>* | STypePosition -> Position |

#### CBaseQualities Vtbl

| # | name | signature |
|---|------|-----------|
| 0 | __vecDelDtor | void*(CBaseQualities*, unsigned int) |
| 1 | EnchantFloat | int(CBaseQualities*, unsigned int, long double*) |
| 2 | GetFloatEnchantmentDetails | int(CBaseQualities*, unsigned int, EnchantedQualityDetails*) |
| 3 | InqRunRate | int(CBaseQualities*, float*) |
| 4 | InqMaxRunRate | int(CBaseQualities*, float*) |
| 5 | InqJumpVelocity | int(CBaseQualities*, float, float*) |
| 6 | CanJump | int(CBaseQualities*, float) |
| 7 | JumpStaminaCost | int(CBaseQualities*, float, int*) |
| 8 | Pack | unsigned int(CBaseQualities*, void**, unsigned int) |
| 9 | UnPack | int(CBaseQualities*, void**, unsigned int) |
| 10 | InqWeenieTypeString | int(CBaseQualities*, char*, unsigned int) |

#### CBaseQualities -- Functions

| function | VA | RVA | conv | C++ signature |
|----------|-----|-----|------|---------------|
| InqInt | 0x00590C20 | 0x190C20 | thiscall | int InqInt(unsigned int, int*, int raw, int allow_negative) |
| SetInt | 0x00591430 | 0x191430 | thiscall | int SetInt(unsigned int, int) |
| RemoveInt | 0x00591400 | 0x191400 | thiscall | int RemoveInt(unsigned int) |
| InqInt64 | 0x00590C70 | 0x190C70 | thiscall | int InqInt64(unsigned int, __int64*) |
| SetInt64 | 0x00591530 | 0x191530 | thiscall | int SetInt64(unsigned int, __int64) |
| RemoveInt64 | 0x00591500 | 0x191500 | thiscall | int RemoveInt64(unsigned int) |
| InqBool | 0x00590CA0 | 0x190CA0 | thiscall | int InqBool(unsigned int, int*) |
| SetBool | 0x00591640 | 0x191640 | thiscall | int SetBool(unsigned int, int) |
| RemoveBool | 0x00591610 | 0x191610 | thiscall | int RemoveBool(unsigned int) |
| InqFloat | 0x00590CD0 | 0x190CD0 | thiscall | int InqFloat(unsigned int, long double*, int raw) |
| SetFloat | 0x00591740 | 0x191740 | thiscall | int SetFloat(unsigned int, long double) |
| RemoveFloat | 0x00591710 | 0x191710 | thiscall | int RemoveFloat(unsigned int) |
| InqString | 0x005919F0 | 0x1919F0 | thiscall | int InqString(unsigned int, PStringBase\<char\>*) |
| SetString | 0x00591CC0 | 0x191CC0 | thiscall | int SetString(unsigned int, PStringBase\<char\>*) |
| RemoveString | 0x005925F0 | 0x1925F0 | thiscall | int RemoveString(unsigned int) |
| InqDataID | 0x00590D20 | 0x190D20 | thiscall | int InqDataID(unsigned int, IDClass*) |
| SetDataID | 0x00591820 | 0x191820 | thiscall | int SetDataID(unsigned int, IDClass) |
| RemoveDataID | 0x00592220 | 0x192220 | thiscall | int RemoveDataID(unsigned int) |
| InqInstanceID | 0x00590D50 | 0x190D50 | thiscall | int InqInstanceID(unsigned int, unsigned int*) |
| SetInstanceID | 0x00591920 | 0x191920 | thiscall | int SetInstanceID(unsigned int, unsigned int) |
| InqPosition | 0x00590D80 | 0x190D80 | thiscall | int InqPosition(unsigned int, Position*) |
| SetPosition | 0x00591DA0 | 0x191DA0 | thiscall | int SetPosition(unsigned int, Position*) |
| RemovePosition | 0x00592250 | 0x192250 | thiscall | int RemovePosition(unsigned int) |
| GetPackSize | 0x00596C30 | 0x196C30 | thiscall | unsigned int GetPackSize() |

---

### Attribute

| # | field | C# type | notes |
|---|-------|---------|-------|
| 0 | a0 | PackObj | base |
| 1 | _level_from_cp | UInt32 | computed level from CP |
| 2 | _init_level | UInt32 | starting level |
| 3 | _cp_spent | UInt32 | CP invested |

#### Attribute -- Functions

| function | VA | RVA | conv | C++ signature |
|----------|-----|-----|------|---------------|
| __Ctor(Attribute*) | 0x00558430 | 0x158430 | thiscall | Attribute::Attribute(Attribute*) |
| LevelFromExperience | 0x005CBB00 | 0x1CBB00 | thiscall | unsigned int LevelFromExperience(unsigned int xp) |
| ExperienceToLevel | 0x005CBB10 | 0x1CBB10 | thiscall | unsigned int ExperienceToLevel(unsigned int level) |
| UnPack | 0x005CBB20 | 0x1CBB20 | thiscall | int UnPack(void**, unsigned int) |

---

### SecondaryAttribute

| # | field | C# type | notes |
|---|-------|---------|-------|
| 0 | a0 | Attribute | base (PackObj + _level_from_cp + _init_level + _cp_spent) |
| 1 | _current_level | UInt32 | current value (health/stamina/mana) |

#### SecondaryAttribute -- Functions

| function | VA | RVA | conv | C++ signature |
|----------|-----|-----|------|---------------|
| __Ctor(SecondaryAttribute*) | 0x00558460 | 0x158460 | thiscall | SecondaryAttribute::SecondaryAttribute(SecondaryAttribute*) |
| LevelFromExperience | 0x005CBB70 | 0x1CBB70 | thiscall | unsigned int LevelFromExperience(unsigned int) |
| ExperienceToLevel | 0x005CBB80 | 0x1CBB80 | thiscall | unsigned int ExperienceToLevel(unsigned int) |
| Pack | 0x005CBB90 | 0x1CBB90 | thiscall | unsigned int Pack(void**, unsigned int) |
| UnPack | 0x005CBBC0 | 0x1CBBC0 | thiscall | int UnPack(void**, unsigned int) |

---

### AttributeCache

| # | field | C# type | notes |
|---|-------|---------|-------|
| 0 | a0 | PackObj | base |
| 1 | _strength | Attribute* | |
| 2 | _endurance | Attribute* | |
| 3 | _quickness | Attribute* | |
| 4 | _coordination | Attribute* | |
| 5 | _focus | Attribute* | |
| 6 | _self | Attribute* | |
| 7 | _health | SecondaryAttribute* | |
| 8 | _stamina | SecondaryAttribute* | |
| 9 | _mana | SecondaryAttribute* | |

#### AttributeCache -- Functions

| function | VA | RVA | conv | C++ signature |
|----------|-----|-----|------|---------------|
| __Ctor | 0x005CD5F0 | 0x1CD5F0 | thiscall | AttributeCache::AttributeCache() |
| InqAttribute(stype,UInt32*) | 0x005CD430 | 0x1CD430 | thiscall | int InqAttribute(unsigned int, unsigned int*) |
| InqAttribute(stype,Attribute*) | 0x005CD620 | 0x1CD620 | thiscall | int InqAttribute(unsigned int, Attribute*) |
| SetAttribute(stype,Attribute*) | 0x005CD690 | 0x1CD690 | thiscall | int SetAttribute(unsigned int, Attribute*) |
| SetAttribute(stype,UInt32) | 0x005CD860 | 0x1CD860 | thiscall | int SetAttribute(unsigned int, unsigned int) |
| InqAttribute2nd(stype,SecondaryAttribute*) | 0x005CDA20 | 0x1CDA20 | thiscall | int InqAttribute2nd(unsigned int, SecondaryAttribute*) |
| InqAttribute2nd(stype,UInt32*) | 0x005CD520 | 0x1CD520 | thiscall | int InqAttribute2nd(unsigned int, unsigned int*) |
| SetAttribute2nd(stype,SecondaryAttribute*) | 0x005CDA90 | 0x1CDA90 | thiscall | int SetAttribute2nd(unsigned int, SecondaryAttribute*) |
| SetAttribute2nd(stype,UInt32) | 0x005CDBA0 | 0x1CDBA0 | thiscall | int SetAttribute2nd(unsigned int, unsigned int) |

---

### Skill

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | notes |
|---|-------|---------|-------|
| 0 | a0 | PackObj | base |
| 1 | _sac | SKILL_ADVANCEMENT_CLASS | untrained/trained/specialized |
| 2 | _pp | UInt32 | practice points |
| 3 | _init_level | UInt32 | starting level |
| 4 | _level_from_pp | UInt32 | computed from _pp |
| 5 | _resistance_of_last_check | int | |
| 6 | _last_used_time | Double | 8-byte; offsets non-trivial after here |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

#### Skill -- Functions

| function | VA | RVA | conv | C++ signature |
|----------|-----|-----|------|---------------|
| __Ctor | 0x0049B020 | 0x09B020 | thiscall | Skill::Skill() |
| SetSkillAdvancementClass | 0x005CB8B0 | 0x1CB8B0 | thiscall | void SetSkillAdvancementClass(SKILL_ADVANCEMENT_CLASS) |
| Pack | 0x005CB990 | 0x1CB990 | thiscall | unsigned int Pack(void**, unsigned int) |
| UnPack | 0x005CBA30 | 0x1CBA30 | thiscall | int UnPack(void**, unsigned int) |

---

### Body

| # | field | C# type | notes |
|---|-------|---------|-------|
| 0 | a0 | PackObj | base |
| 1 | _body_part_table | PackableHashTable\<UInt32,BodyPart\> | keyed by body-part location |

#### Body -- Functions

| function | VA | RVA | conv | C++ signature |
|----------|-----|-----|------|---------------|
| __Ctor | 0x005905B0 | 0x1905B0 | thiscall | Body::Body() |
| UnPack | 0x005D2040 | 0x1D2040 | thiscall | int UnPack(void**, unsigned int) |

---

### BodyPart

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | notes |
|---|-------|---------|-------|
| 0 | a0 | PackObj | base |
| 1 | _dtype | DAMAGE_TYPE | |
| 2 | _dval | int | damage value |
| 3 | _dvar | Single | damage variance |
| 4 | _acache | ArmorCache | embedded armor cache |
| 5 | _bh | BODY_HEIGHT | |
| 6 | _bpsd | BodyPartSelectionData* | hit selection probabilities |

#### BodyPart -- Functions

| function | VA | RVA | conv | C++ signature |
|----------|-----|-----|------|---------------|
| __Ctor | 0x0058FFF0 | 0x18FFF0 | thiscall | BodyPart::BodyPart() |
| __Ctor(BodyPart*) | 0x005D2460 | 0x1D2460 | thiscall | BodyPart::BodyPart(BodyPart*) |
| GetPackSize | 0x005D20A0 | 0x1D20A0 | thiscall | unsigned int GetPackSize() |
| Pack | 0x005D2210 | 0x1D2210 | thiscall | unsigned int Pack(void**, unsigned int) |
| UnPack | 0x005D22A0 | 0x1D22A0 | thiscall | int UnPack(void**, unsigned int) |

---

### ArmorCache

| # | field | C# type | notes |
|---|-------|---------|-------|
| 0 | a0 | PackObj | base |
| 1 | _base_armor | int | |
| 2 | _armor_vs_slash | int | |
| 3 | _armor_vs_pierce | int | |
| 4 | _armor_vs_bludgeon | int | |
| 5 | _armor_vs_cold | int | |
| 6 | _armor_vs_fire | int | |
| 7 | _armor_vs_acid | int | |
| 8 | _armor_vs_electric | int | |
| 9 | _armor_vs_nether | int | |

---

### EnchantedQualityDetails

All fields are Double (8-byte); offsets not tabulated.

| # | field | C# type |
|---|-------|---------|
| 0 | rRawValue | Double |
| 1 | rValueIncreasingMultiplier | Double |
| 2 | rValueDecreasingMultiplier | Double |
| 3 | rValueIncreasingAdditive | Double |
| 4 | rValueDecreasingAdditive | Double |

---

### StatMod

| # | field | C# type | notes |
|---|-------|---------|-------|
| 0 | a0 | PackObj | base |
| 1 | type | UInt32 | stat-mod type key |
| 2 | key | UInt32 | stype key |
| 3 | val | Single | modifier value |

#### StatMod -- Functions

| function | VA | RVA | conv | C++ signature |
|----------|-----|-----|------|---------------|
| Pack | 0x005BE160 | 0x1BE160 | thiscall | unsigned int Pack(void**, unsigned int) |

---

### EventFilter

| # | field | C# type | notes |
|---|-------|---------|-------|
| 0 | a0 | PackObj | base |
| 1 | num_events | UInt32 | |
| 2 | event_filter | UInt32* | pointer to filter array |

---

### IconData

| # | field | C# type | notes |
|---|-------|---------|-------|
| 0 | a0 | LongHashData | hash key/next |
| 1 | m_idIcon | UInt32 | icon DID |
| 2 | m_idCustomOverlay | UInt32 | overlay DID |
| 3 | m_idCustomUnderlay | UInt32 | underlay DID |
| 4 | m_itemType | ITEM_TYPE | |
| 5 | m_effects | UInt32 | UI effect bitmask |
| 6 | m_pIcon | Graphic* | |
| 7 | m_pDragIcon | Graphic* | |

#### IconData -- Functions

| function | VA | RVA | conv | C++ signature |
|----------|-----|-----|------|---------------|
| __Ctor | 0x0058E7B0 | 0x18E7B0 | thiscall | IconData::IconData(ACCWeenieObject*, int id) |
| UpdateIcons | 0x0058E800 | 0x18E800 | thiscall | int UpdateIcons(ACCWeenieObject*) |
| RenderIcons | 0x0058DFB0 | 0x18DFB0 | thiscall | void RenderIcons(ACCWeenieObject*) |

---

## Property-System Enumerations (STypes)

These are ordinal enums starting from 0 (UNDEF=0). Values below are 1-based ordinals (first real member = 1) since the source defines them in declaration order without explicit hex values.

### STypeAttribute

```
UNDEF = 0
STRENGTH = 1
ENDURANCE = 2
QUICKNESS = 3
COORDINATION = 4
FOCUS = 5
SELF = 6
```

### STypeAttribute2nd

```
UNDEF = 0
MAX_HEALTH = 1
HEALTH = 2
MAX_STAMINA = 3
STAMINA = 4
MAX_MANA = 5
MANA = 6
```

### STypeBool (selected members -- 133 total)

```
UNDEF = 0
STUCK = 1
OPEN = 2
LOCKED = 3
ROT_PROOF = 4
ALLEGIANCE_UPDATE_REQUEST = 5
AI_USES_MANA = 6
AI_USE_HUMAN_MAGIC_ANIMATIONS = 7
ALLOW_GIVE = 8
CURRENTLY_ATTACKING = 9
ATTACKER_AI = 10
IGNORE_COLLISIONS = 11
REPORT_COLLISIONS = 12
ETHEREAL = 13
GRAVITY_STATUS = 14
LIGHTS_STATUS = 15
SCRIPTED_COLLISION = 16
INELASTIC = 17
VISIBILITY = 18
ATTACKABLE = 19
SAFE_SPELL_COMPONENTS = 20
ADVOCATE_STATE = 21
INSCRIBABLE = 22
DESTROY_ON_SELL = 23
UI_HIDDEN = 24
IGNORE_HOUSE_BARRIERS = 25
HIDDEN_ADMIN = 26
PK_WOUNDER = 27
PK_KILLER = 28
NO_CORPSE = 29
UNDER_LIFESTONE_PROTECTION = 30
ITEM_MANA_UPDATE_PENDING = 31
GENERATOR_STATUS = 32
RESET_MESSAGE_PENDING = 33
DEFAULT_OPEN = 34
DEFAULT_LOCKED = 35
DEFAULT_ON = 36
OPEN_FOR_BUSINESS = 37
IS_FROZEN = 38
DEAL_MAGICAL_ITEMS = 39
LOGOFF_IM_DEAD = 40
REPORT_COLLISIONS_AS_ENVIRONMENT = 41
ALLOW_EDGE_SLIDE = 42
ADVOCATE_QUEST = 43
IS_ADMIN = 44
IS_ARCH = 45
IS_SENTINEL = 46
IS_ADVOCATE = 47
CURRENTLY_POWERING_UP = 48
GENERATOR_ENTERED_WORLD = 49
NEVER_FAIL_CASTING = 50
VENDOR_SERVICE = 51
AI_IMMOBILE = 52
DAMAGED_BY_COLLISIONS = 53
IS_DYNAMIC = 54
IS_HOT = 55
IS_AFFECTING = 56
AFFECTS_AIS = 57
SPELL_QUEUE_ACTIVE = 58
GENERATOR_DISABLED = 59
IS_ACCEPTING_TELLS = 60
LOGGING_CHANNEL = 61
OPENS_ANY_LOCK = 62
UNLIMITED_USE = 63
GENERATED_TREASURE_ITEM = 64
IGNORE_MAGIC_RESIST = 65
IGNORE_MAGIC_ARMOR = 66
AI_ALLOW_TRADE = 67
SPELL_COMPONENTS_REQUIRED = 68
IS_SELLABLE = 69
IGNORE_SHIELDS_BY_SKILL = 70
NODRAW = 71
ACTIVATION_UNTARGETED = 72
HOUSE_HAS_GOTTEN_PRIORITY_BOOT_POS = 73
GENERATOR_AUTOMATIC_DESTRUCTION = 74
HOUSE_HOOKS_VISIBLE = 75
HOUSE_REQUIRES_MONARCH = 76
HOUSE_HOOKS_ENABLED = 77
HOUSE_NOTIFIED_HUD_OF_HOOK_COUNT = 78
AI_ACCEPT_EVERYTHING = 79
IGNORE_PORTAL_RESTRICTIONS = 80
REQUIRES_BACKPACK_SLOT = 81
DONT_TURN_OR_MOVE_WHEN_GIVING = 82
NPC_LOOKS_LIKE_OBJECT = 83
IGNORE_CLO_ICONS = 84
APPRAISAL_HAS_ALLOWED_WIELDER = 85
CHEST_REGEN_ON_CLOSE = 86
LOGOFF_IN_MINIGAME = 87
PORTAL_SHOW_DESTINATION = 88
PORTAL_IGNORES_PK_ATTACK_TIMER = 89
NPC_INTERACTS_SILENTLY = 90
RETAINED = 91
IGNORE_AUTHOR = 92
LIMBO = 93
APPRAISAL_HAS_ALLOWED_ACTIVATOR = 94
EXISTED_BEFORE_ALLEGIANCE_XP_CHANGES = 95
IS_DEAF = 96
IS_PSR = 97
INVINCIBLE = 98
IVORYABLE = 99
DYABLE = 100
CAN_GENERATE_RARE = 101
CORPSE_GENERATED_RARE = 102
NON_PROJECTILE_MAGIC_IMMUNE = 103
ACTD_RECEIVED_ITEMS = 104
EXECUTING_EMOTE = 105
FIRST_ENTER_WORLD_DONE = 106
RECALLS_DISABLED = 107
RARE_USES_TIMER = 108
ACTD_PREORDER_RECEIVED_ITEMS = 109
AFK = 110
IS_GAGGED = 111
PROC_SPELL_SELF_TARGETED = 112
IS_ALLEGIANCE_GAGGED = 113
EQUIPMENT_SET_TRIGGER_PIECE = 114
UNINSCRIBE = 115
WIELD_ON_USE = 116
CHEST_CLEARED_WHEN_CLOSED = 117
NEVER_ATTACK = 118
SUPPRESS_GENERATE_EFFECT = 119
TREASURE_CORPSE = 120
EQUIPMENT_SET_ADD_LEVEL = 121
BARBER_ACTIVE = 122
TOP_LAYER_PRIORITY = 123
NO_HELD_ITEM_SHOWN = 124
LOGIN_AT_LIFESTONE = 125
OLTHOI_PK = 126
ACCOUNT_15_DAYS = 127
HAD_NO_VITAE = 128
NO_OLTHOI_TALK = 129
AUTOWIELD_LEFT = 130
MERGE_LOCKED = 131
```

### STypeDID (60 members)

```
UNDEF = 0
SETUP = 1
MOTION_TABLE = 2
SOUND_TABLE = 3
COMBAT_TABLE = 4
QUALITY_FILTER = 5
PALETTE_BASE = 6
CLOTHINGBASE = 7
ICON = 8
EYES_TEXTURE = 9
NOSE_TEXTURE = 10
MOUTH_TEXTURE = 11
DEFAULT_EYES_TEXTURE = 12
DEFAULT_NOSE_TEXTURE = 13
DEFAULT_MOUTH_TEXTURE = 14
HAIR_PALETTE = 15
EYES_PALETTE = 16
SKIN_PALETTE = 17
HEAD_OBJECT = 18
ACTIVATION_ANIMATION = 19
INIT_MOTION = 20
ACTIVATION_SOUND = 21
PHYSICS_EFFECT_TABLE = 22
USE_SOUND = 23
USE_TARGET_ANIMATION = 24
USE_TARGET_SUCCESS_ANIMATION = 25
USE_TARGET_FAILURE_ANIMATION = 26
USE_USER_ANIMATION = 27
SPELL = 28
SPELL_COMPONENT = 29
PHYSICS_SCRIPT = 30
LINKED_PORTAL_ONE = 31
WIELDED_TREASURE_TYPE = 32
INVENTORY_TREASURE_TYPE = 33
SHOP_TREASURE_TYPE = 34
DEATH_TREASURE_TYPE = 35
MUTATE_FILTER = 36
ITEM_SKILL_LIMIT = 37
USE_CREATE_ITEM = 38
DEATH_SPELL = 39
VENDORS_CLASSID = 40
ITEM_SPECIALIZED_ONLY = 41
HOUSEID = 42
ACCOUNT_HOUSEID = 43
RESTRICTION_EFFECT = 44
CREATION_MUTATION_FILTER = 45
TSYS_MUTATION_FILTER = 46
LAST_PORTAL = 47
LINKED_PORTAL_TWO = 48
ORIGINAL_PORTAL = 49
ICON_OVERLAY = 50
ICON_OVERLAY_SECONDARY = 51
ICON_UNDERLAY = 52
AUGMENTATION_MUTATION_FILTER = 53
AUGMENTATION_EFFECT = 54
PROC_SPELL = 55
AUGMENTATION_CREATE_ITEM = 56
ALTERNATE_CURRENCY = 57
BLUE_SURGE_SPELL = 58
YELLOW_SURGE_SPELL = 59
RED_SURGE_SPELL = 60
OLTHOI_DEATH_TREASURE_TYPE = 61
```

### STypeFloat (selected -- 172 members through WEAPON_AURA_MANA_CONV)

```
UNDEF = 0
HEARTBEAT_INTERVAL = 1
HEARTBEAT_TIMESTAMP = 2
HEALTH_RATE = 3
STAMINA_RATE = 4
MANA_RATE = 5
HEALTH_UPON_RESURRECTION = 6
STAMINA_UPON_RESURRECTION = 7
MANA_UPON_RESURRECTION = 8
START_TIME = 9
STOP_TIME = 10
RESET_INTERVAL = 11
SHADE = 12
ARMOR_MOD_VS_SLASH = 13
ARMOR_MOD_VS_PIERCE = 14
ARMOR_MOD_VS_BLUDGEON = 15
ARMOR_MOD_VS_COLD = 16
ARMOR_MOD_VS_FIRE = 17
ARMOR_MOD_VS_ACID = 18
ARMOR_MOD_VS_ELECTRIC = 19
COMBAT_SPEED = 20
WEAPON_LENGTH = 21
DAMAGE_VARIANCE = 22
CURRENT_POWER_MOD = 23
ACCURACY_MOD = 24
STRENGTH_MOD = 25
MAXIMUM_VELOCITY = 26
ROTATION_SPEED = 27
MOTION_TIMESTAMP = 28
WEAPON_DEFENSE = 29
WIMPY_LEVEL = 30
VISUAL_AWARENESS_RANGE = 31
AURAL_AWARENESS_RANGE = 32
PERCEPTION_LEVEL = 33
POWERUP_TIME = 34
MAX_CHARGE_DISTANCE = 35
CHARGE_SPEED = 36
BUY_PRICE = 37
SELL_PRICE = 38
DEFAULT_SCALE = 39
LOCKPICK_MOD = 40
REGENERATION_INTERVAL = 41
REGENERATION_TIMESTAMP = 42
GENERATOR_RADIUS = 43
TIME_TO_ROT = 44
DEATH_TIMESTAMP = 45
PK_TIMESTAMP = 46
VICTIM_TIMESTAMP = 47
LOGIN_TIMESTAMP = 48
CREATION_TIMESTAMP = 49
MINIMUM_TIME_SINCE_PK = 50
... (full set has 172 members; last = WEAPON_AURA_MANA_CONV = 171)
CRITICAL_MULTIPLIER = 116
MANA_CONVERSION_MOD = 124
WEAPON_MISSILE_DEFENSE = 130
WEAPON_MAGIC_DEFENSE = 131
ELEMENTAL_DAMAGE_MOD = 133
ABSORB_MAGIC_DAMAGE = 139
ARMOR_MOD_VS_NETHER = 146
RESIST_NETHER = 147
COOLDOWN_DURATION = 148
WEAPON_AURA_OFFENSE = 149
WEAPON_AURA_DEFENSE = 150
WEAPON_AURA_ELEMENTAL = 151
WEAPON_AURA_MANA_CONV = 152 (approx ordinal -- sequential from source)
```

### STypeInt (selected -- 390 members through ENLIGHTENMENT)

```
UNDEF = 0
ITEM_TYPE = 1
CREATURE_TYPE = 2
PALETTE_TEMPLATE = 3
CLOTHING_PRIORITY = 4
ENCUMB_VAL = 5
ITEMS_CAPACITY = 6
CONTAINERS_CAPACITY = 7
MASS = 8
LOCATIONS = 9
CURRENT_WIELDED_LOCATION = 10
MAX_STACK_SIZE = 11
STACK_SIZE = 12
STACK_UNIT_ENCUMB = 13
STACK_UNIT_MASS = 14
STACK_UNIT_VALUE = 15
ITEM_USEABLE = 16
RARE_ID = 17
UI_EFFECTS = 18
VALUE = 19
COIN_VALUE = 20
TOTAL_EXPERIENCE = 21
AVAILABLE_CHARACTER = 22
TOTAL_SKILL_CREDITS = 23
AVAILABLE_SKILL_CREDITS = 24
LEVEL = 25
ACCOUNT_REQUIREMENTS = 26
ARMOR_TYPE = 27
ARMOR_LEVEL = 28
DAMAGE = 42
DAMAGE_TYPE = 43
DEFAULT_COMBAT_STYLE = 44
WEAPON_SKILL = 46
AMMO_TYPE = 49
COMBAT_MODE = 38
NUM_DEATHS = 41
PHYSICS_STATE = 91
MATERIAL_TYPE = 128
PLAYER_KILLER_STATUS = 131
HERITAGE_GROUP = 184
... (full sequential list has 390 members; last = ENLIGHTENMENT)
DAMAGE_RATING = 270
DAMAGE_RESIST_RATING = 271
CRIT_RATING = 274
CRIT_DAMAGE_RATING = 275
ENLIGHTENMENT = 289 (approx ordinal)
```

### STypeInt64

```
UNDEF = 0
TOTAL_EXPERIENCE = 1
AVAILABLE_EXPERIENCE = 2
AUGMENTATION_COST = 3
ITEM_TOTAL_XP = 4
ITEM_BASE_XP = 5
AVAILABLE_LUMINANCE = 6
MAXIMUM_LUMINANCE = 7
INTERACTION_REQS = 8
```

### STypeIID (50 members)

```
UNDEF = 0
OWNER = 1
CONTAINER = 2
WIELDER = 3
FREEZER = 4
VIEWER = 5
GENERATOR = 6
SCRIBE = 7
CURRENT_COMBAT_TARGET = 8
CURRENT_ENEMY = 9
PROJECTILE_LAUNCHER = 10
CURRENT_ATTACKER = 11
CURRENT_DAMAGER = 12
CURRENT_FOLLOW_TARGET = 13
CURRENT_APPRAISAL_TARGET = 14
CURRENT_FELLOWSHIP_APPRAISAL_TARGET = 15
ACTIVATION_TARGET = 16
CREATOR = 17
VICTIM = 18
KILLER = 19
VENDOR = 20
CUSTOMER = 21
BONDED = 22
WOUNDER = 23
ALLEGIANCE = 24
PATRON = 25
MONARCH = 26
COMBAT_TARGET = 27
HEALTH_QUERY_TARGET = 28
LAST_UNLOCKER = 29
CRASH_AND_TURN_TARGET = 30
ALLOWED_ACTIVATOR = 31
HOUSE_OWNER = 32
HOUSE = 33
SLUMLORD = 34
MANA_QUERY_TARGET = 35
CURRENT_GAME = 36
REQUESTED_APPRAISAL_TARGET = 37
ALLOWED_WIELDER = 38
ASSIGNED_TARGET = 39
LIMBO_SOURCE = 40
SNOOPER = 41
TELEPORTED_CHARACTER = 42
PET = 43
PET_OWNER = 44
PET_DEVICE = 45
```

### STypePosition (27 members)

```
UNDEF = 0
LOCATION = 1
DESTINATION = 2
INSTANTIATION = 3
SANCTUARY = 4
HOME = 5
ACTIVATION_MOVE = 6
TARGET = 7
LINKED_PORTAL_ONE = 8
LAST_PORTAL = 9
PORTAL_STORM = 10
CRASH_AND_TURN = 11
PORTAL_SUMMON_LOC = 12
HOUSE_BOOT = 13
LAST_OUTSIDE_DEATH = 14
LINKED_LIFESTONE = 15
LINKED_PORTAL_TWO = 16
SAVE_1..SAVE_9 = 17..25
RELATIVE_DESTINATION = 26
TELEPORTED_CHARACTER = 27
```

### STypeSkill (54 members)

```
UNDEF = 0
AXE = 1
BOW = 2
CROSSBOW = 3
DAGGER = 4
MACE = 5
MELEE_DEFENSE = 6
MISSILE_DEFENSE = 7
SLING = 8
SPEAR = 9
STAFF = 10
SWORD = 11
THROWN_WEAPON = 12
UNARMED_COMBAT = 13
ARCANE_LORE = 14
MAGIC_DEFENSE = 15
MANA_CONVERSION = 16
SPELLCRAFT = 17
ITEM_APPRAISAL = 18
PERSONAL_APPRAISAL = 19
DECEPTION = 20
HEALING = 21
JUMP = 22
LOCKPICK = 23
RUN = 24
AWARENESS = 25
ARMS_AND_ARMOR_REPAIR = 26
CREATURE_APPRAISAL = 27
WEAPON_APPRAISAL = 28
ARMOR_APPRAISAL = 29
MAGIC_ITEM_APPRAISAL = 30
CREATURE_ENCHANTMENT = 31
ITEM_ENCHANTMENT = 32
LIFE_MAGIC = 33
WAR_MAGIC = 34
LEADERSHIP = 35
LOYALTY = 36
FLETCHING = 37
ALCHEMY = 38
COOKING = 39
SALVAGING = 40
TWO_HANDED_COMBAT = 41
GEARCRAFT = 42
VOID_MAGIC = 43
HEAVY_WEAPONS = 44
LIGHT_WEAPONS = 45
FINESSE_WEAPONS = 46
MISSILE_WEAPONS = 47
SHIELD = 48
DUAL_WIELD = 49
RECKLESSNESS = 50
SNEAK_ATTACK = 51
DIRTY_FIGHTING = 52
CHALLENGE = 53
SUMMONING = 54
```

### STypeString (50 members)

```
UNDEF = 0
NAME = 1
TITLE = 2
SEX = 3
HERITAGE_GROUP = 4
TEMPLATE = 5
ATTACKERS_NAME = 6
INSCRIPTION = 7
SCRIBE_NAME = 8
VENDORS_NAME = 9
FELLOWSHIP = 10
MONARCHS_NAME = 11
LOCK_CODE = 12
KEY_CODE = 13
USE = 14
SHORT_DESC = 15
LONG_DESC = 16
ACTIVATION_TALK = 17
USE_MESSAGE = 18
ITEM_HERITAGE_GROUP_RESTRICTION = 19
PLURAL_NAME = 20
MONARCHS_TITLE = 21
ACTIVATION_FAILURE = 22
SCRIBE_ACCOUNT = 23
TOWN_NAME = 24
CRAFTSMAN_NAME = 25
USE_PK_SERVER_ERROR = 26
SCORE_CACHED_TEXT = 27
SCORE_DEFAULT_ENTRY_FORMAT = 28
SCORE_FIRST_ENTRY_FORMAT = 29
SCORE_LAST_ENTRY_FORMAT = 30
SCORE_ONLY_ENTRY_FORMAT = 31
SCORE_NO_ENTRY = 32
QUEST = 33
GENERATOR_EVENT = 34
PATRONS_TITLE = 35
HOUSE_OWNER_NAME = 36
QUEST_RESTRICTION = 37
APPRAISAL_PORTAL_DESTINATION = 38
TINKER_NAME = 39
IMBUER_NAME = 40
HOUSE_OWNER_ACCOUNT = 41
DISPLAY_NAME = 42
DATE_OF_BIRTH = 43
THIRD_PARTY_API = 44
KILL_QUEST = 45
AFK = 46
ALLEGIANCE_NAME = 47
AUGMENTATION_ADD_QUEST = 48
KILL_QUEST_2 = 49
KILL_QUEST_3 = 50
USE_SENDS_SIGNAL = 51
GEAR_PLATING_NAME_STRING = 52
```

---

## Notes / Gotchas

- **Accessing stats from bridge code**: `CBaseQualities` stores all SType tables as `PackableHashTable<UInt32,T>*` pointers. To read a property, dereference the table pointer, call its `lookup(key)` method. The C# `Get(STypeX)` helpers show the exact pattern. Null pointer (no entry) returns the enum default.
- **STypeInt vs STypeInt64**: `TOTAL_EXPERIENCE` appears in both enums (ordinal 21 in STypeInt, ordinal 1 in STypeInt64). The Int64 version is authoritative for XP; the Int32 one is a legacy duplicate -- do not conflate them.
- **Attribute access path**: `ACCWeenieObject.m_pQualities` -> `PlayerDesc.a0` (CACQualities) -> `CACQualities._attribCache` for cached fast access, or `CACQualities.a1` (CBaseQualities) tables for raw storage. Both paths exist; the cache is for runtime use.
- **InqSkill ordinal matches STypeSkill**: The same `unsigned int stype` argument is an ordinal from `STypeSkill` (1-54). No separate magic numbers.
- **STypeBool EXECUTING_EMOTE comment**: Source has `// NOTE: Missing 1 retasked in an attempt to deal with vendor and NPC issue` -- the ordinal is not contiguous at that point. Future agents should treat ordinal 105 as correct but note the irregularity.
- **OnStatUpdated**: Two overloads exist at different VAs -- (stype, UInt32 id) at 0x0058F050 and (stype, int val) at 0x0058ED50. A third variant at 0x0058D4B0 / 0x0058EFB0 differs in second-arg type (IDClass vs raw int/id). Match overload by second argument type.
- **selectedID global** (0x00871E54, RVA 0x471E54): the currently selected object ID -- relevant for input-write-back (targeting).
