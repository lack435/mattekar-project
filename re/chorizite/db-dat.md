# DB / DAT -- Database & Cache Layer

Covers the client's DAT-file access, object-cache, serialization, and async I/O pipeline; relevant to the offline asset-extraction pipeline.

Source: `Chorizite.NativeClientBootstrapper/AcClient/DB.cs`, `AcClient/enum.cs`, `AcClient/_AcClient.cs`, `AcClient/_Todo.cs`

---

## Enums

### DATFILE_TYPE

```
UNDEF_DISK          = 0x0
PORTAL_DATFILE      = 0x1
CELL_DATFILE        = 0x2
LOCAL_DATFILE       = 0x3
FORCE_32_BIT_DATFILE_TPE = 0x7FFFFFFF
```

### CLCache::DatFileIndex (embedded in CLCache)

```
PortalDatIndex  = 0x0
LocalDatIndex   = 0x1
CellDatIndex    = 0x2
HighResDatIndex = 0x3
nDatFiles       = 0x4
```

### CACHE_OBJECT_CODES

```
CACHE_OBJECT_INVALID     = 0xFFFFFFFE
CACHE_OBJECT_NET_GETTING = 0xFFFFFFFF
CACHE_OBJECT_LOOKING     = 0x0
CACHE_OBJECT_IN_FILE     = 0x1
CACHE_OBJECT_IN_MEMORY   = 0x2
```

### DDDEvent (Dynamic Data Delivery events)

```
DDD_PatchtimeInterrogation = 0x0
DDD_RegionSet              = 0x1
DDD_PatchtimePending       = 0x2
DDD_PatchtimeBegin         = 0x3
DDD_PatchtimeEnd           = 0x4
DDD_DataDownloaded         = 0x5
DDD_DynamicDataRequested   = 0x6
DDD_DataError              = 0x7
```

### _E0971427BCD5BF40126DFC935D5F9371 (CLCache::m_DDDState type)

```
dddIdle                  = 0x0
dddInterrogationReceved  = 0x1
dddPatching              = 0x2
dddEndSent               = 0x3
dddRunTime               = 0x4
```

### AsyncCache::AsyncOperation

```
opAsyncGet                   = 0x0
opAsyncPurge                 = 0x1
opAsyncSave                  = 0x2
opAsyncCacheNextAsyncOperation = 0x3
```

### CLCache::CCLCacheAsyncOperation

```
opAsyncBeginDDD              = 0x3
opCLCacheNextAsyncOperation  = 0x4
```

### Archive::tagUnpacking / tagPacking

```
Unpacking = 0x0
Packing   = 0x0
```

---

## Struct: QualifiedDataID

Two 32-bit fields; used everywhere as the universal DAT key.

| # | field | C# type | notes |
|---|-------|---------|-------|
| 0 | Type  | UInt32  | dbtype / cache index |
| 1 | ID    | UInt32  | IDClass<_tagDataID,32,0> |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

---

## Struct: DBObj

Base of all database objects loaded from DAT.

| # | field | C# type | C++ type | notes |
|---|-------|---------|---------|-------|
| 0 | a0 | Interface | Interface | vtable + IUnknown |
| 1 | m_dataCategory | UInt32 | unsigned int | |
| 2 | m_bLoaded | Byte | bool | |
| 3 | m_timeStamp | Double | double | 8-byte; offsets break after here |
| 4 | m_pNext | DBObj* | DBObj* | freelist / LRU link |
| 5 | m_pLast | DBObj* | DBObj* | freelist / LRU link |
| 6 | m_pMaintainer | DBOCache* | DBOCache* | owning cache |
| 7 | m_numLinks | int | int | ref-count style |
| 8 | m_DID | UInt32 | IDClass<_tagDataID,32,0> | data ID |
| 9 | m_AllowedInFreeList | Byte | bool | |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

### DBObj -- Functions

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| __Ctor(id) | 0x00415460 | 0x015460 | thiscall | DBObj(IDClass<_tagDataID,32,0>) |
| AddRef | 0x004153D0 | 0x0153D0 | thiscall | unsigned int AddRef() |
| AddToDataGraph | 0x004153C0 | 0x0153C0 | thiscall | void AddToDataGraph() |
| FillDataGraph | 0x00415760 | 0x015760 | thiscall | void FillDataGraph(IDataGraph*) |
| Get(qdid) | 0x00415430 | 0x015430 | cdecl | DBObj* Get(QualifiedDataID*) |
| GetByEnum | 0x00415730 | 0x015730 | cdecl | DBObj* GetByEnum(int,int,unsigned int) |
| GetDIDByEnum | 0x00415640 | 0x015640 | cdecl | IDClass* GetDIDByEnum(result*,int,int) |
| InitLoad | 0x004154A0 | 0x0154A0 | cdecl | bool InitLoad() |
| PreFetch | 0x00415450 | 0x015450 | cdecl | CACHE_OBJECT_CODES PreFetch(QualifiedDataID*) |
| QueryInterface | 0x004154C0 | 0x0154C0 | thiscall | TResult* QueryInterface(TResult*,Turbine_GUID*,void**) |
| Release | 0x00415400 | 0x015400 | thiscall | unsigned int Release() |
| ReloadFromDisk | 0x00415520 | 0x015520 | thiscall | bool ReloadFromDisk() |
| Remove(pObj) | 0x00415610 | 0x015610 | cdecl | void Remove(DBObj*) |
| SaveToDisk | 0x00415550 | 0x015550 | thiscall | bool SaveToDisk(PreprocHeader*) |
| Serialize | 0x00415590 | 0x015590 | thiscall | void Serialize(Archive*) |

---

## Struct: DBOCache

Per-type object cache holding loaded DBObjs; one per dbtype.

| # | field | C# type | C++ type | notes |
|---|-------|---------|---------|-------|
| 0 | vfptr | DBOCache.Vtbl* | vtable | |
| 1 | m_ObjTable | AutoGrowHashTable<UInt32,PTR<DBObj>> | | DID -> DBObj map |
| 2 | m_dbtype | UInt32 | unsigned int | |
| 3 | m_fidelityTable | HashTable<UInt32,Single> | | |
| 4 | m_fCanKeepFreeObjs | Byte | bool | |
| 5 | m_fKeepFreeObjs | Byte | bool | |
| 6 | m_bFreelistActive | Byte | bool | |
| 7 | m_freelistDef | FreelistDef | FreelistDef (embedded) | |
| 8 | m_pOldestFree | DBObj* | DBObj* | freelist head |
| 9 | m_pYoungestFree | DBObj* | DBObj* | freelist tail |
| 10 | m_nFree | UInt32 | unsigned int | |
| 11 | m_nTotalCount | UInt32 | unsigned int | |
| 12 | m_pfnAllocator | delegate* cdecl | DBObj*(__cdecl*)() | function ptr |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

### DBOCache.Vtbl -- virtual functions

| slot | name | C++ signature |
|---|---|---|
| 0 | __vecDelDtor | void*(DBOCache*,unsigned int) |
| 1-2 | (gap 8 bytes) | |
| 3 | GetCollection | Collection*(DBOCache*,IDClass) |
| 4 | SetCollection | bool(DBOCache*,Collection*) |
| 5 | Release | unsigned int(DBOCache*,IDClass) |
| 6 | AddObj | bool(DBOCache*,DBObj*) |
| 7 | RemoveObj | bool(DBOCache*,IDClass) |
| 8 | CanLoadFromDisk | bool(DBOCache*) |
| 9 | CanRequestFromNet | bool(DBOCache*) |
| 10 | FlushFreeObjects | void(DBOCache*) |
| 11 | SaveObjectToDisk | bool(DBOCache*,PreprocHeader*,DBObj*) |
| 12 | ReloadObject | bool(DBOCache*,IDClass) |
| 13 | LastWords | void(DBOCache*) |
| 14 | AddObj_Internal | bool(DBOCache*,DBObj*) |
| 15 | RemoveObj_Internal | void(DBOCache*,DBObj*) |
| 16 | FreeObject | void(DBOCache*,DBObj*) |
| 17 | DestroyObj | void(DBOCache*,DBObj*) |
| 18 | FreelistAdd | void(DBOCache*,DBObj*) |
| 19 | FreelistRemove | void(DBOCache*,DBObj*) |
| 20 | FreelistRemoveOldest | DBObj*(DBOCache*) |

### DBOCache -- Functions

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| AddObj | 0x00416950 | 0x016950 | thiscall | bool AddObj(DBObj*) |
| DestroyObj | 0x00416C80 | 0x016C80 | thiscall | void DestroyObj(DBObj*) |
| FlushFreeObjects | 0x00416B10 | 0x016B10 | thiscall | void FlushFreeObjects() |
| FreeObject | 0x004169A0 | 0x0169A0 | thiscall | void FreeObject(DBObj*) |
| FreelistAdd | 0x00416B50 | 0x016B50 | thiscall | void FreelistAdd(DBObj*) |
| FreelistRemove | 0x004169F0 | 0x0169F0 | thiscall | void FreelistRemove(DBObj*) |
| FreelistRemoveOldest | 0x00416A50 | 0x016A50 | thiscall | DBObj* FreelistRemoveOldest() |
| GetFreeObj | 0x00416A70 | 0x016A70 | thiscall | DBObj* GetFreeObj() |
| GetIfInMemory | 0x00416EB0 | 0x016EB0 | thiscall | DBObj* GetIfInMemory(bool) |
| GetIfUsing | 0x00416F40 | 0x016F40 | thiscall | DBObj* GetIfUsing(IDClass) |
| IsInMemory | 0x00416C50 | 0x016C50 | thiscall | bool IsInMemory(IDClass) |
| KeepFreeObjects | 0x00416970 | 0x016970 | thiscall | bool KeepFreeObjects(bool) |
| Release | 0x00416FA0 | 0x016FA0 | thiscall | unsigned int Release(IDClass) |
| ReloadObject | 0x00416B30 | 0x016B30 | thiscall | bool ReloadObject(IDClass) |
| RemoveObj | 0x00416E40 | 0x016E40 | thiscall | bool RemoveObj(IDClass) |
| UseTime | 0x00416AC0 | 0x016AC0 | thiscall | void UseTime() |

---

## Struct: DBCache

The singleton cache manager; owns all DBOCaches and the CLCache disk layer.

| # | field | C# type | notes |
|---|-------|---------|-------|
| 0 | a0 | Interface | IUnknown vtable |
| 1 | a1 | AsyncCache | async get/put engine |
| 2 | m_cTurbineRefCount | Turbine_RefCount | ref-count with vtable |
| 3 | m_MasterMapID | UInt32 | |
| 4 | m_CurrentRegion | UInt32 | |
| 5 | m_LocalLanguage | UInt32 | |
| 6 | m_bRuntime | Byte | |
| 7 | m_bIsClient | Byte | |
| 8 | m_bIsServer | Byte | |
| 9 | m_pDataGraph | IDataGraph* | dependency graph |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

### DBCache -- Globals

| name | VA | RVA | type |
|---|---|---|---|
| s_pCache | 0x00837BAC | 0x437BAC | DBCache** |
| s_EngDataPackVer | 0x008185E8 | 0x4185E8 | int* |
| s_GameDataPackVer | 0x008185F0 | 0x4185F0 | int* |
| s_GameCellPackVer | 0x008185F4 | 0x4185F4 | int* |
| s_GameDidPackVer | 0x008185F8 | 0x4185F8 | int* |

### DBCache -- Functions

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| __Ctor | 0x00415320 | 0x015320 | thiscall | DBCache() |
| AddRef | 0x00415270 | 0x015270 | thiscall | unsigned int AddRef() |
| AddToDataGraph(obj) | 0x00413DE0 | 0x013DE0 | cdecl | void AddToDataGraph(DBObj*) |
| AskForLastWords | 0x00414480 | 0x014480 | thiscall | void AskForLastWords() |
| DestroyObjectCaches | 0x00415040 | 0x015040 | thiscall | void DestroyObjectCaches() |
| FlushFreeObjects | 0x004144E0 | 0x0144E0 | thiscall | void FlushFreeObjects(unsigned int) |
| Get(did,dbtype) | 0x00413B80 | 0x013B80 | cdecl | DBObj* Get(IDClass,unsigned int) |
| GetCurrentRegion | 0x00413A50 | 0x013A50 | cdecl | bool GetCurrentRegion(unsigned int*) |
| GetDBOCache(dbtype) | 0x00414590 | 0x014590 | cdecl | DBOCache* GetDBOCache(unsigned int) |
| GetDBOCache() | 0x004146B0 | 0x0146B0 | thiscall | DBOCache* GetDBOCache(QualifiedDataID*) |
| GetDIDFromEnum | 0x00413BF0 | 0x013BF0 | thiscall | IDClass* GetDIDFromEnum(result*,int,int) |
| GetDIDFromEnumStatic | 0x00413BC0 | 0x013BC0 | cdecl | IDClass* GetDIDFromEnumStatic(result*,int,int) |
| GetFromEnum | 0x00413CC0 | 0x013CC0 | thiscall | DBObj* GetFromEnum(int,int,unsigned int) |
| GetFromEnumStatic | 0x00413A00 | 0x013A00 | cdecl | DBObj* GetFromEnumStatic(int,int,unsigned int) |
| GetLocalLanguage | 0x00413B00 | 0x013B00 | cdecl | unsigned int GetLocalLanguage() |
| Init | 0x004141E0 | 0x0141E0 | thiscall | bool Init(bool,PStringBase<char>*) |
| IsClient | 0x00413A90 | 0x013A90 | cdecl | bool IsClient() |
| IsLoader | 0x006A1050 | 0x2A1050 | thiscall | bool IsLoader() |
| IsRunTime | 0x00413A70 | 0x013A70 | cdecl | bool IsRunTime() |
| IsServer | 0x00413AB0 | 0x013AB0 | cdecl | bool IsServer() |
| KeepFreeObjects | 0x00414620 | 0x014620 | thiscall | bool KeepFreeObjects(bool,unsigned int) |
| PreFetch | 0x00414FE0 | 0x014FE0 | thiscall | CACHE_OBJECT_CODES PreFetch(QualifiedDataID*) |
| PreFetchStatic | 0x00413A30 | 0x013A30 | cdecl | CACHE_OBJECT_CODES PreFetchStatic(QualifiedDataID*) |
| QueryInterface | 0x00415210 | 0x015210 | thiscall | TResult* QueryInterface(TResult*,Turbine_GUID*,void**) |
| Release | 0x00415280 | 0x015280 | thiscall | unsigned int Release() |
| ReloadObject | 0x00413D20 | 0x013D20 | thiscall | bool ReloadObject(IDClass,unsigned int) |
| ResetCache | 0x004139D0 | 0x0139D0 | thiscall | void ResetCache() |
| SetLocalLanguage | 0x00413AE0 | 0x013AE0 | cdecl | bool SetLocalLanguage(unsigned int,bool) |
| SetMasterMapDID | 0x00413B60 | 0x013B60 | thiscall | IDClass* SetMasterMapDID(result*,IDClass) |
| SetRegion | 0x00413AD0 | 0x013AD0 | thiscall | bool SetRegion(unsigned int) |
| SetShutdown | 0x004152B0 | 0x0152B0 | thiscall | bool SetShutdown(bool) |
| UnloadCellData | 0x004143F0 | 0x0143F0 | thiscall | bool UnloadCellData() |
| UseTime | 0x00414390 | 0x014390 | thiscall | void UseTime() |

---

## Struct: CLCache

The DAT-file cache (inherits ThreadedCache). Manages 4 open DAT files (portal, local, cell, highres).

| # | field | C# type | notes |
|---|-------|---------|-------|
| 0 | a0 | ThreadedCache | base: DBCache + thread |
| 1 | a1 | CPluginManagerTemplate<CDDDStatusPlugin> | DDD plugin mgr |
| 2 | m_DatFiles | SmartArray<PTR<DiskController>> | array of 4 open DAT files |
| 3 | m_fReadOnly | Byte | |
| 4 | m_fEngineOnly | Byte | |
| 5 | m_ridDDDRegion | UInt32 | |
| 6 | m_DDDState | _E0971427...  | DDDState enum |
| 7 | m_MissingIters | SmartArray<MissingIteration> | |
| 8 | m_PendingDownloads | AutoGrowHashTable<QualifiedDataID,PTR<MissingIteration>> | |
| 9 | m_DatFileByIDTable | HashTable<UInt64,PTR<DiskController>> | lookup by 64-bit file ID |
| 10 | m_EarlySaves | SmartArray<QualifiedDataID> | |
| 11 | m_cbEarlySaves | UInt32 | |
| 12 | m_eNameRuleLanguage | UInt32 | |
| 13 | m_pNetQueue | NIList<NetBlob>* | |
| 14 | m_strDatFilePath | PStringBase<UInt16> | |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

### CLCache -- Functions (verified addresses)

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| __Ctor | 0x004FCF90 | 0x0FCF90 | thiscall | CLCache() |
| AdoptAndDeliverMessage | 0x004F85B0 | 0x0F85B0 | thiscall | TResult* AdoptAndDeliverMessage(TResult*,FakeMessageData*) |
| AsyncGetFromOtherSources | 0x004F8C50 | 0x0F8C50 | thiscall | bool AsyncGetFromOtherSources(QualifiedDataID*,DBOCache*) |
| AsyncSaveDDDMessage | 0x004F8E90 | 0x0F8E90 | thiscall | AsyncContext* AsyncSaveDDDMessage(result*,DDD_DataMessage*) |
| GetDiskController | 0x004F9B40 | 0x0F9B40 | thiscall | DiskController* GetDiskController(QualifiedDataID*,uint64) |
| Init | 0x004FA8B0 | 0x0FA8B0 | thiscall | bool Init(PStringBase<char>*,bool,bool,bool,bool,unsigned int,int) |
| Init_Internal | 0x004FB850 | 0x0FB850 | thiscall | void Init_Internal() |
| InqDatIDStamp | 0x004F8570 | 0x0F8570 | thiscall | bool InqDatIDStamp(DatIDStamp*) |
| IsDatFileLoaded | 0x004F9C30 | 0x0F9C30 | thiscall | bool IsDatFileLoaded(uint64) |
| LoadHighResDat | 0x004FADF0 | 0x0FADF0 | thiscall | void LoadHighResDat() |
| NotifyDDDEvent | 0x004F8CB0 | 0x0F8CB0 | thiscall | void NotifyDDDEvent(DDDEvent,unsigned int) |
| OnBeginDDD | 0x004FA660 | 0x0FA660 | thiscall | void OnBeginDDD(DDD_BeginDDDMessage*) |
| OnBeginDDDRequestFinished | 0x004FB4E0 | 0x0FB4E0 | thiscall | void OnBeginDDDRequestFinished(CAsyncBeginDDDRequest*) |
| OnEndDDD | 0x004FB450 | 0x0FB450 | thiscall | void OnEndDDD() |
| OnRequestFinished | 0x004F7FA0 | 0x0F7FA0 | thiscall | void OnRequestFinished(AsyncCache::CAsyncRequest*) |
| OnSaveRequestFinished | 0x004FCEB0 | 0x0FCEB0 | thiscall | void OnSaveRequestFinished(CAsyncSaveRequest*) |
| OnServerInterrogation | 0x004FAF80 | 0x0FAF80 | thiscall | void OnServerInterrogation(DDD_InterrogationMessage*) |
| QueryInterface | 0x004F8380 | 0x0F8380 | thiscall | TResult* QueryInterface(TResult*,Turbine_GUID*,void**) |
| RemovePendingDownload | 0x004FB290 | 0x0FB290 | thiscall | bool RemovePendingDownload(QualifiedDataID*) |
| ResetCache | 0x004F7F40 | 0x0F7F40 | thiscall | void ResetCache() |
| SetLanguageInternal | 0x004F95F0 | 0x0F95F0 | thiscall | bool SetLanguageInternal(unsigned int,bool) |
| SetNetQueue | 0x004F7F70 | 0x0F7F70 | thiscall | void SetNetQueue(NIList<NetBlob*>*) |
| SetRegion | 0x004F92D0 | 0x0F92D0 | thiscall | bool SetRegion(unsigned int) |
| UseTime | 0x004FCBE0 | 0x0FCBE0 | thiscall | void UseTime() |
| WorkerExecuteBeginDDDRequest | 0x004F8430 | 0x0F8430 | thiscall | void WorkerExecuteBeginDDDRequest(CAsyncBeginDDDRequest*) |
| WorkerExecuteRequest | 0x004F7F80 | 0x0F7F80 | thiscall | void WorkerExecuteRequest(AsyncCache::CAsyncRequest*) |

---

## Struct: DiskController

Wraps a single open DAT file (B-tree + block allocator).

| # | field | C# type | notes |
|---|-------|---------|-------|
| 0 | a0 | DiskConBase | base with vtable + flags |
| 1 | block_man_m | CLBlockAllocator | block-level I/O |
| 2 | did_tree_m | BTree | B-tree index over DIDs |
| 3 | filename_m | PStringBase<char> | file path |
| 4 | file_info_m | DiskFileInfo_t | on-disk header |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

### DiskController -- Functions (verified)

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| __Ctor | 0x00671F80 | 0x271F80 | thiscall | DiskController() |
| Close | 0x00671360 | 0x271360 | thiscall | bool Close() |
| DeleteData | 0x00671D00 | 0x271D00 | thiscall | bool DeleteData(IDClass,int) |
| DeleteDataByMask | 0x006722B0 | 0x2722B0 | thiscall | bool DeleteDataByMask(IDClass,IDClass) |
| GetDatIDStamp | 0x004F8E10 | 0x0F8E10 | thiscall | DatIDStamp* GetDatIDStamp(result*) |
| GetFilename | 0x004F8E30 | 0x0F8E30 | thiscall | PStringBase<char>* GetFilename() |
| GetMasterMapDID | 0x004F8E40 | 0x0F8E40 | thiscall | IDClass* GetMasterMapDID(result*) |
| HowmuchFreeSpace | 0x004F8E00 | 0x0F8E00 | thiscall | int HowmuchFreeSpace() |
| InitFile | 0x006723D0 | 0x2723D0 | thiscall | bool InitFile(DiskConInitInfo*) |
| LoadDataEx | 0x00671B60 | 0x271B60 | thiscall | bool LoadDataEx(IDClass,Cache_Pack_t*,BTEntry*,unsigned int) |
| SaveDataEx | 0x00672060 | 0x272060 | thiscall | bool SaveDataEx(BTEntry*,Cache_Pack_t*,unsigned int) |

---

## Struct: DiskConBase

Base of DiskController; carries type flags and vtable.

| # | field | C# type | notes |
|---|-------|---------|-------|
| 0 | vfptr | DiskConBase.Vtbl* | |
| 1 | initialized_fm | Byte | |
| 2 | read_only_fm | Byte | |
| 3 | expandable_fm | Byte | |
| 4 | data_set_lm | DATFILE_TYPE | UInt32 enum |
| 5 | data_subset_lm | UInt32 | |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

### DiskConBase -- Functions (verified)

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| GetDatFileID | 0x004F8DB0 | 0x0F8DB0 | thiscall | uint64 GetDatFileID() |
| IsExpandable | 0x004F8DF0 | 0x0F8DF0 | thiscall | bool IsExpandable() |
| IsInitialized | 0x004F8DD0 | 0x0F8DD0 | thiscall | bool IsInitialized() |
| IsReadOnly | 0x004F8DE0 | 0x0F8DE0 | thiscall | bool IsReadOnly() |

---

## Struct: DiskFileInfo_t

On-disk header block (read/written as raw bytes at file offset 0).

| # | field | C# type | notes |
|---|-------|---------|-------|
| 0 | magic_ | int | file magic |
| 1 | iBlockSize_ | int | |
| 2 | fileSize_ | UInt32 | |
| 3 | data_set_lm | DATFILE_TYPE | UInt32 enum |
| 4 | data_subset_lm | UInt32 | |
| 5 | firstFree_ | int | |
| 6 | finalFree_ | int | |
| 7 | iFreeBlocks_ | int | |
| 8 | btreeRoot_ | int | offset of B-tree root node |
| 9 | young_lru_lm | int | |
| 10 | old_lru_lm | int | |
| 11 | use_lru_fm | Byte | |
| 12 | master_map_id_m | UInt32 | master-map DID |
| 13 | eng_pack_vnum | int | engine pack version |
| 14 | game_pack_vnum | int | game pack version |
| 15 | id_vnum | DatIDStamp | embedded struct |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

---

## Struct: DiskConInitInfo

Initialization parameters for DiskController::InitFile.

| # | field | C# type | notes |
|---|-------|---------|-------|
| 0 | file | PStringBase<char> | filename (narrow) |
| 1 | path | PStringBase<UInt16> | path (wide) |
| 2 | data_set_lm | DATFILE_TYPE | |
| 3 | data_subset_lm | UInt32 | |
| 4 | open_flags_lm | UInt32 | |
| 5 | file_size_lm | int | |
| 6 | block_size_lm | int | |
| 7 | eng_pack_vnum | int | |
| 8 | game_pack_vnum | int | |
| 9 | eng_only | Byte | |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

### DiskConInitInfo -- Functions

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| __Ctor | 0x004F8720 | 0x0F8720 | thiscall | DiskConInitInfo(PStringBase<char>*,PStringBase<unsigned short>*,DATFILE_TYPE,unsigned int,unsigned int,int,int,int,int,bool) |

---

## Struct: BTEntry

Single B-tree leaf entry (16 bytes packed).

| # | field | C# type | notes |
|---|-------|---------|-------|
| 0 | compver_ | UInt32 | bits[0]=comp, bits[1-15]=resv, bits[16-31]=ver |
| 1 | GID_ | UInt32 | data ID (DID) |
| 2 | Offset_ | int | file offset of data block |
| 3 | size_ | UInt32 | data block size |
| 4 | date_ | int | datestamp |
| 5 | iter_ | int | iteration number |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

---

## Struct: BTMemNode

In-memory B-tree node (cache entry wrapping BTNode).

| # | field | C# type | notes |
|---|-------|---------|-------|
| 0 | time_stamp_lm | int | LRU stamp |
| 1 | dirty_fm | Byte | |
| 2 | ahead_pm | BTMemNode* | LRU list forward |
| 3 | behind_pm | BTMemNode* | LRU list backward |
| 4 | offset_m | int | disk offset of this node |
| 5 | node_m | BTNode | embedded node (large: 62+1+61 ints) |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

---

## Struct: BTNode

On-disk B-tree node.

| # | field | C# type | notes |
|---|-------|---------|-------|
| 0 | NextNode_[62] | fixed int[62] | child node offsets |
| 1 | NumEntries_ | int | |
| 2 | Entry_[61] | fixed int[61] | BTEntry array (stored as raw ints) |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

---

## Struct: Archive

Serialization buffer used for packing/unpacking DBObjs.

| # | field | C# type | notes |
|---|-------|---------|-------|
| 0 | vfptr | Archive.Vtbl* | |
| 1 | m_flags | UInt32 | |
| 2 | m_hrError | TResult | |
| 3 | m_buffer | SmartBuffer | |
| 4 | m_currOffset | UInt32 | |
| 5 | m_pcUserDataHash | HashTable<UInt32,PTR<Interface>>* | |
| 6 | m_pVersionStack | IArchiveVersionStack* | |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

### Archive -- Globals

| name | VA | RVA | type |
|---|---|---|---|
| SetCurrentCoreVersion | 0x008183B8 | 0x4183B8 | Archive::tagSetCurrentCoreVersion* |

### Archive -- Functions (selected, verified)

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| CheckAlignment | 0x0040AD10 | 0x00AD10 | thiscall | void CheckAlignment(unsigned int) |
| CreateVersionStack | 0x0040AEF0 | 0x00AEF0 | thiscall | void CreateVersionStack() |
| GetBytes | 0x0040ACF0 | 0x00ACF0 | thiscall | char* GetBytes(unsigned int) |
| GetRemainingBuffer | 0x0040A920 | 0x00A920 | thiscall | SmartBuffer* GetRemainingBuffer(result*) |
| GetSerializedBuffer | 0x0040A900 | 0x00A900 | thiscall | SmartBuffer* GetSerializedBuffer(result*) |
| GetSizeLeft | 0x0040A8F0 | 0x00A8F0 | thiscall | unsigned int GetSizeLeft() |
| GetSizeUsed | 0x0040A8D0 | 0x00A8D0 | thiscall | unsigned int GetSizeUsed() |
| InitForPacking | 0x0040AFB0 | 0x00AFB0 | thiscall | void InitForPacking(ArchiveInitializer*,SmartBuffer*) |
| InitForUnpacking | 0x0040B020 | 0x00B020 | thiscall | void InitForUnpacking(ArchiveInitializer*,SmartBuffer*) |
| InitVersionStack | 0x0040A940 | 0x00A940 | thiscall | void InitVersionStack() |
| PeekBytes | 0x0040AC70 | 0x00AC70 | thiscall | char* PeekBytes(unsigned int,unsigned int) |
| SetCheckpointing | 0x0040A9D0 | 0x00A9D0 | thiscall | void SetCheckpointing(bool) |
| SetCurrentPosition | 0x0040A8E0 | 0x00A8E0 | thiscall | void SetCurrentPosition(unsigned int) |
| SetDBLoader | 0x0040AA10 | 0x00AA10 | thiscall | void SetDBLoader(bool) |
| SetVersionByToken | 0x0040AA70 | 0x00AA70 | thiscall | bool SetVersionByToken(unsigned int,unsigned int) |
| SetWordAligned | 0x0040AA30 | 0x00AA30 | thiscall | void SetWordAligned(bool) |
| UsingDBLoader | 0x0040A9F0 | 0x00A9F0 | thiscall | bool UsingDBLoader() |

---

## Struct: SmartBuffer

Reference-counted buffer slice used by Archive and Cache_Pack_t.

| # | field | C# type | notes |
|---|-------|---------|-------|
| 0 | m_startOffset | UInt32 | |
| 1 | m_size | UInt32 | |
| 2 | m_masterBuffer | GrowBuffer* | |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

### SmartBuffer -- Functions (selected, verified)

| function | VA | RVA | conv | notes |
|---|---|---|---|---|
| __Ctor() | 0x00406D60 | 0x006D60 | thiscall | default ctor |
| __Ctor(addr,size) | 0x00407060 | 0x007060 | thiscall | borrow external buffer |
| Borrow | 0x004073B0 | 0x0073B0 | thiscall | |
| GetBuffer | 0x00406D80 | 0x006D80 | thiscall | returns char* |
| GetSize | 0x00406DB0 | 0x006DB0 | thiscall | |
| MakeWindow(result,start) | 0x00407390 | 0x007390 | thiscall | |
| MakeWindow(result,start,size) | 0x00407140 | 0x007140 | thiscall | |

---

## Struct: Cache_Pack_t

Holds packed binary data for one DAT entry (used in load/save paths).

| # | field | C# type | notes |
|---|-------|---------|-------|
| 0 | m_dwOffset | int | file offset (from BTree) |
| 1 | m_iVersion | UInt32 | |
| 2 | m_buff | SmartBuffer | |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

### Cache_Pack_t -- Functions (verified)

| function | VA | RVA | conv | notes |
|---|---|---|---|---|
| SerializeOrWindow | 0x004F88C0 | 0x0F88C0 | thiscall | |

---

## Struct: AsyncCache

Async get/put/purge engine (virtual base of DBCache).

| # | field | C# type | notes |
|---|-------|---------|-------|
| 0 | vfptr | AsyncCache.Vtbl* | large vtable (40+ slots) |
| 1 | m_PendingCallbacks | TDynamicCircularArray<PTR<CCallbackHandler>> | |
| 2 | m_PendingGets | AutoGrowHashTable<QualifiedDataID,PTR<CAsyncGetRequest>> | |
| 3 | m_BusyCallbacks | AutoGrowHashTable<AsyncContext,PTR<CCallbackHandler>> | |
| 4 | dwNextCallbackHandle | UInt32 | |
| 5 | m_bCallingPendingCallbacks | Byte | |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

### AsyncCache -- Functions (selected, verified)

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| __Ctor | 0x0041A210 | 0x01A210 | thiscall | AsyncCache() |
| AddObjToDBOCache | 0x00417720 | 0x017720 | thiscall | bool AddObjToDBOCache(DBObj*,DBOCache*) |
| AsyncGet(qdid) | 0x00419640 | 0x019640 | thiscall | AsyncContext* AsyncGet(result*,unsigned int,QualifiedDataID*,callback*,unsigned int) |
| AsyncGet(qdids) | 0x004196F0 | 0x0196F0 | thiscall | AsyncContext* AsyncGet(result*,unsigned int,QualifiedDataIDArray*,callback*,unsigned int) |
| AsyncGetImmediate | 0x00417EA0 | 0x017EA0 | thiscall | void AsyncGetImmediate(context*,unsigned int,QualifiedDataIDArray*,callback*,unsigned int) |
| AsyncPurge(qdid) | 0x00419850 | 0x019850 | thiscall | AsyncContext* AsyncPurge(result*,QualifiedDataID*,callback*,unsigned int) |
| AsyncSave | 0x004199A0 | 0x0199A0 | thiscall | AsyncContext* AsyncSave(result*,QualifiedDataID*,Cache_Pack_t*,uint64,callback*,unsigned int) |
| BlockingGet | 0x004188D0 | 0x0188D0 | thiscall | DBObj* BlockingGet(unsigned int,QualifiedDataID*) |
| BlockingGetFromDisk | 0x00417CF0 | 0x017CF0 | thiscall | DBObj* BlockingGetFromDisk(QualifiedDataID*,DBOCache*) |
| BlockingLoadInto | 0x00417C60 | 0x017C60 | thiscall | bool BlockingLoadInto(DBObj*,QualifiedDataID*,DBOCache*) |
| BlockingPurge | 0x00417860 | 0x017860 | thiscall | bool BlockingPurge(QualifiedDataID*) |
| BlockingSave | 0x00417880 | 0x017880 | thiscall | bool BlockingSave(QualifiedDataID*,Cache_Pack_t*) |
| CallPendingCallbacks | 0x00417BC0 | 0x017BC0 | thiscall | void CallPendingCallbacks() |
| CreateContext | 0x004195F0 | 0x0195F0 | thiscall | AsyncContext* CreateContext(result*,callback*,unsigned int) |
| EnqueueAsyncRequest | 0x00417960 | 0x017960 | thiscall | void EnqueueAsyncRequest(CAsyncRequest*) |
| FlushPendingRequests | 0x00419C40 | 0x019C40 | thiscall | void FlushPendingRequests() |
| GetFreeObj | 0x00417770 | 0x017770 | thiscall | DBObj* GetFreeObj(QualifiedDataID*,DBOCache*) |
| GetIfInMemory | 0x00417740 | 0x017740 | thiscall | DBObj* GetIfInMemory(QualifiedDataID*,DBOCache*) |
| IsOnDisk | 0x00418840 | 0x018840 | thiscall | bool IsOnDisk(QualifiedDataID*) |
| LoadData | 0x004177A0 | 0x0177A0 | thiscall | bool LoadData(QualifiedDataID*,Cache_Pack_t*,uint64) |
| NotifyCallback | 0x00418510 | 0x018510 | thiscall | void NotifyCallback(CAsyncRequest*) |
| OnAsyncGetFinished | 0x00417A30 | 0x017A30 | thiscall | void OnAsyncGetFinished(CAsyncGetRequest*) |
| OnGetRequestFinished | 0x00419330 | 0x019330 | thiscall | void OnGetRequestFinished(CAsyncGetRequest*) |
| OnRequestFinished | 0x004176D0 | 0x0176D0 | thiscall | void OnRequestFinished(CAsyncRequest*) |
| OnSaveRequestFinished | 0x004187A0 | 0x0187A0 | thiscall | void OnSaveRequestFinished(CAsyncSaveRequest*) |
| PurgeData | 0x004177E0 | 0x0177E0 | thiscall | bool PurgeData(QualifiedDataID*,uint64) |
| ReleaseContext | 0x00419BC0 | 0x019BC0 | thiscall | void ReleaseContext(AsyncContext) |
| SaveData | 0x00417820 | 0x017820 | thiscall | bool SaveData(QualifiedDataID*,Cache_Pack_t*,uint64) |
| SerializeFromCachePack | 0x00417AC0 | 0x017AC0 | thiscall | bool SerializeFromCachePack(DBObj*,Cache_Pack_t*) |
| UnhashPendingGet | 0x00419AF0 | 0x019AF0 | thiscall | void UnhashPendingGet(CAsyncGetRequest*,CAsyncGetRequest*) |
| UseTime | 0x00417710 | 0x017710 | thiscall | void UseTime() |

---

## Struct: CAsyncSaveRequest

| # | field | C# type | notes |
|---|-------|---------|-------|
| 0 | a0 | AsyncCache.CAsyncRequest | base |
| 1 | Buf | Cache_Pack_t | packed data |
| 2 | idTargetDatFile | UInt64 | 8-byte; breaks offset run |
| 3 | dwDiskControllerSaveFlags | UInt32 | |
| 4 | idIteration | UInt32 | |
| 5 | pDisk | DiskController* | |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

---

## Struct: ThreadedCache

DBCache derivative with a worker thread for async I/O.

| # | field | C# type | notes |
|---|-------|---------|-------|
| 0 | a0 | DBCache | |
| 1 | a1 | PortalThread | OS thread handle + state |
| 2 | m_WorkerThreadJobQueue | LFQueue<PTR<AsyncCache.CAsyncRequest>> | lock-free producer queue |
| 3 | m_WorkerThreadReplyQueue | LFQueue<PTR<AsyncCache.CAsyncRequest>> | lock-free reply queue |
| 4 | m_evtWorkerHasJobs | PortalEvent | Win32 event |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

### ThreadedCache -- Functions (verified)

| function | VA | RVA | conv | notes |
|---|---|---|---|---|
| EnqueueAsyncRequest | 0x00678C60 | 0x278C60 | thiscall | |
| SetShutdown | 0x006785E0 | 0x2785E0 | thiscall | |
| Startup | 0x00678960 | 0x278960 | thiscall | |
| StopThread | 0x00678610 | 0x278610 | thiscall | |
| WakeForTheReaper | 0x00678630 | 0x278630 | thiscall | |
| WorkerExecuteGetRequest | 0x00678640 | 0x278640 | thiscall | |
| WorkerExecutePurgeRequest | 0x00678670 | 0x278670 | thiscall | |
| WorkerExecuteRequest | 0x006785B0 | 0x2785B0 | thiscall | |
| WorkerExecuteSaveRequest | 0x006786A0 | 0x2786A0 | thiscall | |

---

## Struct: FreelistDef

| # | field | C# type | notes |
|---|-------|---------|-------|
| 0 | m_bRecycle | Byte | |
| 1 | m_bShrink | Byte | |
| 2 | m_nIdealSize | UInt32 | |
| 3 | m_nMaxSize | UInt32 | |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

---

## Struct: GrowBuffer

Ref-counted growable raw buffer (backing store for SmartBuffer).

| # | field | C# type | notes |
|---|-------|---------|-------|
| 0 | a0 | Turbine_RefCount | vtable + m_cRef |
| 1 | m_data | byte* | |
| 2 | m_size | UInt32 | |
| 3 | m_ownsBuffer | Byte | |
| 4 | m_bCanResize | Byte | |
| 5 | m_bAllocateFromFreelist | Byte | |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

### GrowBuffer -- Globals

| name | VA | RVA | type |
|---|---|---|---|
| m_pFreeListLock | 0x00837798 (ptr-to-ptr) | 0x437798 | CSpinLock** |
| m_nFreeListEntries | 0x0083779C | 0x43779C | UInt32* |
| m_FreeList | 0x00837758 | 0x437758 | FreeGrowBuffer** (array[8]) |

---

## Struct: SerializeUsingPackDBObj

Helper that combines DBObj + PackObj for archive serialization.

| # | field | C# type |
|---|-------|---------|
| 0 | DBObj | DBObj |
| 1 | PackObj | PackObj |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

### SerializeUsingPackDBObj -- Functions (verified)

| function | VA | RVA | conv | notes |
|---|---|---|---|---|
| Serialize | 0x004F80D0 | 0x0F80D0 | thiscall | void Serialize(Archive*) |

---

## Struct: CMostlyConsecutiveIntSet

Sorted int set; used in DiskController iteration list serialization.

| # | field | C# type | notes |
|---|-------|---------|-------|
| 0 | vfptr | CMostlyConsecutiveIntSet.Vtbl* | Serialize vtable |
| 1 | m_Ints | SmartArray<int> | |
| 2 | m_bSorted | Byte | |

### CMostlyConsecutiveIntSet -- Functions (verified)

| function | VA | RVA | conv | notes |
|---|---|---|---|---|
| __Ctor | 0x00670FC0 | 0x270FC0 | thiscall | |
| Add | 0x00671280 | 0x271280 | thiscall | bool Add(int) |
| Sort | 0x00670F20 | 0x270F20 | thiscall | void Sort() |

---

## Notes / Gotchas

- **`DBCache::s_pCache`** (RVA `0x437BAC`) is a pointer-to-pointer. Deref once to get the live `DBCache*`. This is the root for all `Get(did, dbtype)` calls.
- **`CLCache::DatFileIndex`** names the 4 open files at indices 0-3. `HighResDatIndex = 3` confirms the datpipe must open `client_highres.dat` explicitly -- `LoadHighResDat()` (RVA `0x0FADF0`) is called separately and is not part of the base `Init()`.
- **`DBCache::Get(did, dbtype)`** (RVA `0x013B80`, cdecl) is the primary synchronous lookup; returns `nullptr` if not in memory. Use `PreFetchStatic` first to prime the disk path.
- **`AsyncCache::BlockingGet`** (RVA `0x0188D0`) and **`BlockingGetFromDisk`** (RVA `0x017CF0`) are the two disk-hit paths; the latter takes an explicit `DBOCache*` parameter.
- **`DiskController::LoadDataEx`** (RVA `0x271B60`) is the verified load path; `LoadData` (not verified, address = 0xDEADBEEF) is the simpler public variant -- use `LoadDataEx` for direct B-tree access.
- **B-tree node size**: `BTNode` holds 62 child pointers + 61 `BTEntry` slots -- each `BTEntry` is 6 x 4 = 24 bytes, so one `BTNode` is ~3 KB on disk. The in-memory `BTMemNode` wrapper adds 20 bytes of overhead.
- **Pack version globals** `s_EngDataPackVer`, `s_GameDataPackVer`, `s_GameCellPackVer`, `s_GameDidPackVer` are compared against the per-file header values in `DiskFileInfo_t.eng_pack_vnum` / `game_pack_vnum` to detect stale cached data.
- `SerializeUsingPackDBObj::Serialize` at RVA `0x0F80D0` is the correct entry point for deserializing archive-packed portal objects (e.g. `CLandBlockInfo`); matches the datpipe export path.
