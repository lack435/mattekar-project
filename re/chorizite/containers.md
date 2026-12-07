# AC Client Template Containers

Covers: HashBase/HashBaseData/HashBaseIter, LongHash, UI64Hash, LongNIHash, LongNIValHash, PackableHashTable, IntrusiveHashTable/HashTable, List variants (_List, LList, DLList, NIList, PackableList, IDList), SmartArray, DArray, SArray, FixedArray, PrimitiveInplaceArray, OldSmartArray, PStringBase (both namespaces), PSRefBuffer / PSRefBufferCharData.

Source: Chorizite.NativeClientBootstrapper/AcClient/Hash.cs ; Chorizite.NativeClientBootstrapper/AcClient/List.cs ; Chorizite.NativeClientBootstrapper/AcClient/Array.cs ; Chorizite.NativeClientBootstrapper/AcClient/PString.cs

---

## HashBase\<T\> (primary object-table container)

All fields are 4-byte types (pointer/IntPtr, T=UInt32/UInt64, Int32, UInt32). Offsets shown for T=UInt32 (4-byte key).

| offset | # | field | C# type | C++ type | notes |
|--------|---|-------|---------|----------|-------|
| 0x00 | 1 | vfptr | `_Vtbl*` | vtable ptr | |
| 0x04 | 2 | table_mask | `T` | `UInt32` / `UInt64` | mask used in bucket arithmetic |
| 0x08 | 3 | key_shift | `Int32` | `int` | right-shift used in hash: `(key ^ (key >> key_shift)) % table_size` |
| 0x0C | 4 | buckets | `HashBaseData<T>**` | bucket array ptr | `buckets[bucket_index]` -> first node in chain |
| 0x10 | 5 | table_size | `UInt32` | `unsigned int` | total number of buckets |
| 0x14 | 6 | fPlacementNew_ | `Int32` | `int` | placement-new flag |

Total size (T=UInt32): 0x18 (24 bytes).

Hash formula: `bucket = (key ^ (key >> key_shift)) % table_size`

### HashBase\<T\> functions

| function | VA | RVA | conv | C++ signature |
|----------|----|-----|------|---------------|
| `~HashBase<UInt32>` | 0x004F7FC0 | 0x0F7FC0 | thiscall | `void HashBase<UInt32>::~HashBase<UInt32>(this)` |
| `InternalInit` | 0x004F7FE0 | 0x0F7FE0 | thiscall | `void HashBase<UInt32>::InternalInit(this, UInt32 _table_size)` |
| `remove<UInt32>` | 0x005085F0 | 0x1085F0 | thiscall | `HashBaseData<UInt32>* HashBase<UInt32>::remove(this, UInt32 key)` |
| `clobber` | 0x00512D10 | 0x112D10 | thiscall | `HashBaseData<UInt32>* HashBase<UInt32>::clobber(this, HashBaseData<UInt32>* newData)` |
| `remove<UInt64>` | 0x0054AC20 | 0x14AC20 | thiscall | `HashBaseData<UInt64>* HashBase<UInt64>::remove(this, UInt64 key)` |

---

## HashBaseData\<T\>

| # | field | C# type | notes |
|---|-------|---------|-------|
| 1 | vfptr | `T` | named "vfptr" but stores T (UInt32/UInt64); Chorizite comment: "don't ask" -- it's the vtable-or-key slot at offset 0 |
| 2 | hash_next | `HashBaseData<T>*` | next node in bucket chain; null = end |
| 3 | id | `T` | the lookup key (same type as vfptr slot) |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

### HashBaseData\<T\> functions

| function | VA | RVA | conv | C++ signature |
|----------|----|-----|------|---------------|
| `__scaDelDtor` | 0x00512DB0 | 0x112DB0 | thiscall | `void* HashBaseData<UInt32>::'scalar deleting destructor'(this, UInt32)` |

---

## HashBaseIter\<T\>

| # | field | C# type | notes |
|---|-------|---------|-------|
| 1 | myHash_ | `HashBase<T>*` | pointer to owning hash |
| 2 | curBucket_ | `UInt32` | current bucket index |
| 3 | curPtr_ | `HashBaseData<T>*` | current node |
| 4 | lastThisChain_ | `HashBaseData<T>*` | previous node in chain (for deletion) |
| 5 | fEnd_ | `Int32` | non-zero = iteration complete |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

### HashBaseIter\<T\> functions

| function | VA | RVA | conv | C++ signature |
|----------|----|-----|------|---------------|
| `Next<UInt32>` | 0x004D8D00 | 0x0D8D00 | thiscall | `void HashBaseIter<UInt32>::Next(this)` |
| `DeleteCurrent<UInt32>` | 0x004F8040 | 0x0F8040 | thiscall | `void HashBaseIter<UInt32>::DeleteCurrent(this)` |
| `DeleteCurrent<UInt64>` | 0x0054AB40 | 0x14AB40 | thiscall | `void HashBaseIter<UInt64>::DeleteCurrent(this)` |
| `Next<UInt64>` | 0x0054ABD0 | 0x14ABD0 | thiscall | `void HashBaseIter<UInt64>::Next(this)` |

---

## LongHash\<T\> / LongHashData / LongHashIter\<T\>

`LongHash<T>` = thin wrapper: single field `HashBase<UInt32> a0`.

`LongHashData` = thin wrapper: single field `HashBaseData<UInt32> a0`.

`LongHashIter<T>` = thin wrapper: single field `HashBaseIter<UInt32> a0`.

### LongHash\<T\> functions

| function | VA | RVA | conv | C++ signature |
|----------|----|-----|------|---------------|
| `lookup` | 0x00522680 | 0x122680 | thiscall | `MotionData* LongHash<MotionData>::lookup(this, unsigned int key)` |

---

## UI64Hash\<T\> / UI64HashData / UI64HashIter\<T\>

`UI64Hash<T>` = thin wrapper: single field `HashBase<UInt64> a0`.

`UI64HashData` = thin wrapper: single field `HashBaseData<UInt64> a0`.

`UI64HashIter<T>` = thin wrapper: single field `HashBaseIter<UInt64> a0`.

### UI64Hash\<T\> functions

| function | VA | RVA | conv | C++ signature |
|----------|----|-----|------|---------------|
| `add` | 0x0054A160 | 0x14A160 | thiscall | `void UI64Hash<NetBlob>::add(this, NetBlob* data)` |
| `destroy_contents` | 0x0054A520 | 0x14A520 | thiscall | `void UI64Hash<ArrivedEphInfo>::destroy_contents(this)` |

---

## LongNIValHash\<T\> / LongNIValHashData\<T\> / LongNIValHashIter\<T\>

`LongNIValHash<T>` wraps `HashBase<UInt32>`.
`LongNIValHashData<T>` = `HashBaseData<UInt32> hash` + `T* data`.
`LongNIValHashIter<T>` wraps `HashBaseIter<UInt32>`.

---

## LongNIHash\<T\> / LongNIHashData\<T\> / LongNIHashIter\<T\>

Simpler non-intrusive hash without vtable.

### LongNIHash\<T\>

| # | field | C# type |
|---|-------|---------|
| 1 | buckets | `LongNIHashData<T>**` |
| 2 | table_size | `Int32` |

### LongNIHashData\<T\>

| # | field | C# type |
|---|-------|---------|
| 1 | next | `LongNIHashData<T>*` |
| 2 | data | `T*` |
| 3 | key | `UInt32` |

### LongNIHashIter\<T\>

| # | field | C# type |
|---|-------|---------|
| 1 | hash | `LongNIHash<T>*` |
| 2 | bucketNo | `Int32` |
| 3 | curDat | `LongNIHashData<T>*` |
| 4 | fDone | `Int32` |

---

## StrHashData

| # | field | C# type |
|---|-------|---------|
| 1 | hash_next | `StrHashData*` |
| 2 | name | `Char*` |

No functions.

---

## PackableHashData\<KEY, DATA\>

| # | field | C# type |
|---|-------|---------|
| 1 | _key | `KEY` |
| 2 | _data | `DATA` |
| 3 | _next | `PackableHashData<KEY,DATA>*` |
| 4 | _hashVal | `Int32` |

---

## PackableHashTable\<KEY, DATA\>

| # | field | C# type | notes |
|---|-------|---------|-------|
| 1 | a0 | `PackObj` | base packable object |
| 2 | m_fThrowawayDuplicateKeysOnUnPack | `Int32` | |
| 3 | _buckets | `PackableHashData<KEY,DATA>**` | |
| 4 | _table_size | `UInt32` | |
| 5 | _currNum | `UInt32` | element count |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

Lookup: `bucket = (*(uint*)&_key) % _table_size`.

### PackableHashTable globals

| name | VA | RVA | type |
|------|----|-----|------|
| `operator_delete` | 0x005DF15E | 0x1DF15E | `void __cdecl(void*)` |

---

## PackableHashIterator\<KEY, DATA\>

| # | field | C# type |
|---|-------|---------|
| 1 | vfptr | `_Vtbl*` |
| 2 | current | `PackableHashData<KEY,DATA>*` |
| 3 | _buckets | `PackableHashData<KEY,DATA>**` |
| 4 | _table_size | `UInt32` |

---

## IntrusiveHashTable\<W, X\>

| # | field | C# type | notes |
|---|-------|---------|-------|
| 1 | vfptr | `_Vtbl*` | |
| 2 | m_aInplaceBuckets | `fixed Int32[23]` | inline bucket storage |
| 3 | m_buckets | `X**` | |
| 4 | m_firstInterestingBucket | `X*` | |
| 5 | m_numBuckets | `UInt32` | |
| 6 | m_numElements | `UInt32` | |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

`HashTable<W,X>` = `_Vtbl* vfptr` + `IntrusiveHashTable<W, HashTableData<W,X>> m_Int32rusiveTable`.

---

## HashTableData\<W, X\>

| # | field | C# type |
|---|-------|---------|
| 1 | m_hashKey | `UInt32` |
| 2 | m_hashNext | `HashTableData<W,X>*` |
| 3 | m_data | `X` |

---

## IntrusiveHashListData\<KEY, DATA\> / IntrusiveHashData\<KEY, DATA\>

`IntrusiveHashData<KEY,DATA>` = `KEY m_hashKey` + `DATA* m_hashNext`.

`IntrusiveHashListData<KEY,DATA>` = `IntrusiveHashData<KEY,DATA>` + `DLListData`.

---

## HashSet\<T\>

| # | field | C# type |
|---|-------|---------|
| 1 | vfptr | `_Vtbl*` |
| 2 | m_Int32rusiveTable | `IntrusiveHashTable<T, HashSetData<T>>` |

`HashSetData<T>` = `UInt32 m_hashKey` + `Int32* m_hashNext`.

---

## List types

### _List\<T\> (by-value doubly-linked)

| # | field | C# type |
|---|-------|---------|
| 1 | vfptr | `_Vtbl*` |
| 2 | _head | `_ListNode<T>*` |
| 3 | _tail | `_ListNode<T>*` |
| 4 | _num_elements | `UInt32` |

`_ListNode<T>` = `T data` + `_ListNode<T>* next` + `_ListNode<T>* prev`.

`_ListIterator<T>` = `_Vtbl* vfptr` + `_ListNode<T>* _current` + `_List<T>* _list`.

`PList<T>` = `PackObj packObj` + `_List<T> list`.

---

### _List_PTR\<T\> (by-pointer doubly-linked)

| # | field | C# type |
|---|-------|---------|
| 1 | vfptr | `_Vtbl*` |
| 2 | _head | `_ListNode_PTR<T>*` |
| 3 | _tail | `_ListNode_PTR<T>*` |
| 4 | _num_elements | `UInt32` |

`_ListNode_PTR<T>` = `T* data` + `_ListNode_PTR<T>* next` + `_ListNode_PTR<T>* prev`.

---

### LList\<T\> / LListBase / LListData

`LList<T>` = single field `LListBase a0`.

| # | field | C# type |
|---|-------|---------|
| 1 | head_ | `LListData*` |
| 2 | tail_ | `LListData*` |

`LListData` = single field `LListData* llist_next` (singly-linked tail pointer stored at head).

#### LListBase functions

| function | VA | RVA | conv | C++ signature |
|----------|----|-----|------|---------------|
| `RemoveTail` | 0x00555870 | 0x155870 | thiscall | `LListData* LListBase::RemoveTail(this)` |

---

### DLList\<T\> / DLListBase / DLListData

`DLList<T>` = single field `DLListBase a0`.

| # | field | C# type |
|---|-------|---------|
| 1 | head_ | `DLListData*` |
| 2 | tail_ | `DLListData*` |

`DLListData` = `DLListData* dllist_next` + `DLListData* dllist_prev`.

#### DLListBase functions

| function | VA | RVA | conv | C++ signature |
|----------|----|-----|------|---------------|
| `InsertAfter` | 0x00410560 | 0x010560 | thiscall | `void DLListBase::InsertAfter(this, DLListData* to_add, DLListData* where)` |
| `Remove` | 0x004105C0 | 0x0105C0 | thiscall | `void DLListBase::Remove(this, DLListData* to_remove)` |

---

### NIList\<T\> / NIListElement\<T\>

`NIListElement<T>` = `T* data_` + `NIListElement<T>* next_`.

| # | field | C# type |
|---|-------|---------|
| 1 | head_ | `NIListElement<T>*` |
| 2 | tail_ | `NIListElement<T>*` |

#### NIList\<T\> functions

| function | VA | RVA | conv | C++ signature |
|----------|----|-----|------|---------------|
| `AddToTail` | 0x004537C0 | 0x0537C0 | thiscall | `void NIList<NetBlob*>::AddToTail(this, NetBlob* inData)` |
| `DeleteContents` | 0x004C59B0 | 0x0C59B0 | thiscall | `void NIList<unsigned long>::DeleteContents(this)` |

---

### PackableList\<T\> / PackableLLNode\<T\>

| # | field | C# type |
|---|-------|---------|
| 1 | a0 | `PackObj` |
| 2 | head | `PackableLLNode<T>*` |
| 3 | tail | `PackableLLNode<T>*` |
| 4 | curNum | `UInt32` |

`PackableLLNode<T>` = `T data` + `PackableLLNode<T>* next` + `PackableLLNode<T>* prev`.

`PackableLLIter<T>` = `Vtbl vfptr` + `PackableLLNode<T>* _current`.

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

#### PackableList\<T\> functions (UInt32 instantiation)

| function | VA | RVA | conv | C++ signature |
|----------|----|-----|------|---------------|
| `InsertTail` | 0x0048BA60 | 0x08BA60 | thiscall | `unsigned int PackableList<UInt32>::InsertTail(this, const UInt32* val)` |
| `InsertPos` | 0x005D42A0 | 0x1D42A0 | thiscall | `unsigned int PackableList<UInt32>::InsertPos(this, unsigned int pos, const UInt32* val)` |
| `UnPack` | 0x0048BA00 | 0x08BA00 | thiscall | `int PackableList<UInt32>::UnPack(this, void** addr, unsigned int size)` |
| `Pack` | 0x0048B710 | 0x08B710 | thiscall | `unsigned int PackableList<UInt32>::Pack(this, void** addr, unsigned int size)` |
| `pack_size` | 0x0048B760 | 0x08B760 | thiscall | `unsigned int PackableList<UInt32>::pack_size(this)` |
| `Flush` | 0x0048B950 | 0x08B950 | thiscall | `void PackableList<UInt32>::Flush(this)` |
| `Remove` | 0x005D4720 | 0x1D4720 | thiscall | `int PackableList<UInt32>::Remove(this, unsigned int* val)` |

---

### IDList / IDListNode

| # | field | C# type |
|---|-------|---------|
| 1 | a0 | `PackObj` |
| 2 | first | `IDListNode*` |
| 3 | last | `IDListNode*` |
| 4 | curNode | `IDListNode*` |
| 5 | numIDs | `int` |
| 6 | curNum | `int` |

`IDListNode` = `UInt32 id` + `IDListNode* prev` + `IDListNode* next`.

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

#### IDList functions

| function | VA | RVA | conv | C++ signature |
|----------|----|-----|------|---------------|
| `SetCurToNext` | 0x005ADC00 | 0x1ADC00 | thiscall | `int IDList::SetCurToNext(this)` |
| `GetNodeByNum` | 0x005ADC40 | 0x1ADC40 | thiscall | `IDListNode* IDList::GetNodeByNum(this, int _num)` |
| `__Ctor` | 0x005ADD00 | 0x1ADD00 | thiscall | `void IDList::IDList(this)` |
| `GetByNum` | 0x005ADE40 | 0x1ADE40 | thiscall | `unsigned int IDList::GetByNum(this, int _num)` |
| `Pack` | 0x005ADF40 | 0x1ADF40 | thiscall | `unsigned int IDList::Pack(this, void** addr, unsigned int size)` |
| `UnPack` | 0x005ADFF0 | 0x1ADFF0 | thiscall | `int IDList::UnPack(this, void** addr, unsigned int size)` |
| `GetPlaceInList` | 0x005ADBA0 | 0x1ADBA0 | thiscall | `int IDList::GetPlaceInList(this, unsigned int _id)` |
| `IsInList` | 0x005ADBD0 | 0x1ADBD0 | thiscall | `int IDList::IsInList(this, unsigned int _id)` |
| `AddAtNum` | 0x005ADD20 | 0x1ADD20 | thiscall | `int IDList::AddAtNum(this, unsigned int _id, int _num, int _addAtEndOnFail)` |
| `SetCurToNum` | 0x005ADF10 | 0x1ADF10 | thiscall | `int IDList::SetCurToNum(this, int _num)` |
| `AddList` | 0x005AE090 | 0x1AE090 | thiscall | `void IDList::AddList(this, IDList* _list)` |
| `Add` | 0x005ADB50 | 0x1ADB50 | thiscall | `void IDList::Add(this, unsigned int _id)` |
| `GetCurID` | 0x005ADC30 | 0x1ADC30 | thiscall | `unsigned int IDList::GetCurID(this)` |
| `RemoveNode` | 0x005ADCA0 | 0x1ADCA0 | thiscall | `int IDList::RemoveNode(this, IDListNode* _node)` |
| `RemoveByID` | 0x005ADDF0 | 0x1ADDF0 | thiscall | `int IDList::RemoveByID(this, unsigned int _id)` |
| `Clear` | 0x005ADE60 | 0x1ADE60 | thiscall | `void IDList::Clear(this)` |
| `__Ctor(copy)` | 0x005AE160 | 0x1AE160 | thiscall | `void IDList::IDList(this, IDList* _list)` |

---

## AVL\<KEY, DATA\> / AVLNode\<KEY, DATA\>

`AVL<KEY,DATA>` = `AVLNode<KEY,DATA>* _root` + `KEY _currNum`.

| # | field | C# type |
|---|-------|---------|
| 1 | _left | `AVLNode<KEY,DATA>*` |
| 2 | _right | `AVLNode<KEY,DATA>*` |
| 3 | _parent | `AVLNode<KEY,DATA>*` |
| 4 | _leftHeight | `Int32` |
| 5 | _rightHeight | `Int32` |
| 6 | _height | `Int32` |
| 7 | _key | `KEY` |
| 8 | _data | `DATA*` |
| 9 | _parentsize | `Byte` |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

---

## Array types

### SmartArray\<T\> (AcClient namespace)

| offset | # | field | C# type | notes |
|--------|---|-------|---------|-------|
| 0x00 | 1 | m_data | `T*` | pointer to element buffer |
| 0x04 | 2 | m_sizeAndDeallocate | `UInt32` | allocated capacity + dealloc flag packed |
| 0x08 | 3 | m_num | `UInt32` | current element count |

Total: 0x0C (12 bytes).

`AC1Legacy.SmartArray<T>` has identical layout (same 3 fields, same order).

`PSmartArray<T>` = `StreamPackObj streamPackObj` + `AC1Legacy.SmartArray<T> array`.

---

### DArray\<T\>

| # | field | C# type |
|---|-------|---------|
| 1 | data | `T**` |
| 2 | blocksize | `UInt32` |
| 3 | next_available | `UInt32` |
| 4 | sizeOf | `UInt32` |

---

### SArray\<T\>

| # | field | C# type |
|---|-------|---------|
| 1 | data | `T**` |
| 2 | sizeOf | `UInt16` |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

---

### FixedArray\<T\>

| offset | # | field | C# type |
|--------|---|-------|---------|
| 0x00 | 1 | m_data | `T*` |
| 0x04 | 2 | m_num | `UInt32` |

`Create` is unverified (0xDEADBEEF in source).

---

### OldSmartArray\<T\>

| # | field | C# type |
|---|-------|---------|
| 1 | data | `T**` |
| 2 | grow_size | `Int32` |
| 3 | mem_size | `Int32` |
| 4 | num_in_array | `Int32` |

---

### PrimitiveInplaceArray\<T\>

| # | field | C# type |
|---|-------|---------|
| 1 | array | `SmartArray<T>` |
| 2 | m_aPrimitiveInplaceMemory | `fixed Int32[16]` |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

---

### PQueueArray\<T, U\> / PQueueNode\<T, U\>

| # | field | C# type |
|---|-------|---------|
| 1 | vfptr | `_Vtbl*` |
| 2 | A | `PQueueNode<T,U>*` |
| 3 | curNumNodes | `Int32` |
| 4 | allocatedNodes | `Int32` |
| 5 | minAllocatedNodes | `Int32` |

`PQueueNode<T,U>` = `T key` + `U* data`.

---

## PStringBase (two distinct namespaces)

There are two separate `PStringBase` types in this codebase:

- **`AC1Legacy.PStringBase<T>`** -- ref-counted, stores `PSRefBuffer<T>* m_buffer`. Used by server-protocol code.
- **`AcClient.PStringBase<T>`** (top-level) -- stores `PSRefBufferCharData<T>* m_charbuffer`. Simpler, no ref-counting in buffer header.

### AC1Legacy.PStringBase\<T\>

| offset | # | field | C# type | notes |
|--------|---|-------|---------|-------|
| 0x00 | 1 | m_buffer | `PSRefBuffer<T>*` | points to ref-counted string buffer |

#### AC1Legacy.PSRefBuffer\<T\>

| # | field | C# type | notes |
|---|-------|---------|-------|
| 1 | _ref | `Turbine_RefCount` | reference count |
| 2 | m_len | `Int32` | string length including null |
| 3 | m_size | `UInt32` | allocated buffer size |
| 4 | m_hash | `UInt32` | cached hash value |
| 5 | m_data | `fixed Int32[128]` | inline character storage |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

#### AC1Legacy.PStringBase\<T\> static function pointers (globals)

| name | VA | RVA | type |
|------|----|-----|------|
| `__Ctor_16` (wchar ctor) | 0x005444D0 | 0x1444D0 | `void __thiscall(PStringBase<UInt16>*, UInt16[])` |
| `__Ctor_` (char ctor from c-str) | 0x0048C3E0 | 0x08C3E0 | `void __thiscall(PStringBase<Char>*, char[])` |
| `__Ctor` (char ctor from int) | 0x004ADBA0 | 0x0ADBA0 | `void __thiscall(PStringBase<Char>*, Int32)` |

#### AC1Legacy.PStringBase\<T\> globals (static data)

| name | VA | RVA | type |
|------|----|-----|------|
| `s_NullBuffer` (char) | 0x008EF11C | 0x4EF11C | `PSRefBuffer<Char>**` |
| `null_string` (char) | 0x008EF120 | 0x4EF120 | `PStringBase<Char>*` |
| `whitespace_string` (char) | 0x008EF124 | 0x4EF124 | `PStringBase<Char>*` |
| `s_NullBuffer_w` (wchar) | 0x008EF12C | 0x4EF12C | `PSRefBuffer<UInt16>**` |
| `null_string_w` (wchar) | 0x008EF130 | 0x4EF130 | `PStringBase<UInt16>*` |
| `whitespace_string_w` (wchar) | 0x008EF134 | 0x4EF134 | `PStringBase<UInt16>*` |

#### AC1Legacy.PStringBase\<T\> methods (key subset)

| function | VA | RVA | conv | C++ signature |
|----------|----|-----|------|---------------|
| `operator=<int>` | 0x004AD9C0 | 0x0AD9C0 | thiscall | `PStringBase<char>* operator=(this, int i_int32)` |
| `operator=<wchar>` | 0x0048A0A0 | 0x08A0A0 | thiscall | `PStringBase<UInt16>* operator=(this, PStringBase<UInt16>* rhs)` |
| `operator==<char>` | 0x004AB9D0 | 0x0AB9D0 | thiscall | `bool operator==(this, PStringBase<char>* rhs)` |
| `operator!=<char>` | 0x004ABA30 | 0x0ABA30 | thiscall | `bool operator!=(this, PStringBase<char>* rhs)` |
| `operator+<char>` | 0x004A2B90 | 0x0A2B90 | thiscall | `PStringBase<char>* operator+(this, result*, rhs*)` |
| `operator+=<char>` | 0x004914F0 | 0x0914F0 | thiscall | `PStringBase<char>* operator+=(this, rhs*)` |
| `GetPackSize` | 0x004FD1F0 | 0x0FD1F0 | thiscall | `unsigned int GetPackSize(this)` |
| `Pack` | 0x004FD290 | 0x0FD290 | thiscall | `unsigned int Pack(this, void** addr, unsigned int size)` |
| `UnPack` | 0x004FD460 | 0x0FD460 | thiscall | `int UnPack(this, void** addr, unsigned int size)` |
| `allocate_ref_buffer<char>` | 0x00403560 | 0x003560 | thiscall | `void allocate_ref_buffer(this, unsigned int len)` |
| `allocate_ref_buffer<wchar>` | 0x00543680 | 0x143680 | thiscall | `void allocate_ref_buffer(this, unsigned int len)` |
| `append_n_chars<char>` | 0x004910C0 | 0x0910C0 | thiscall | `void append_n_chars(this, const char* str, unsigned int count)` |
| `break_reference<char>` | 0x00411870 | 0x011870 | thiscall | `void break_reference(this)` |
| `clear<char>` | 0x004AB990 | 0x0AB990 | thiscall | `void clear(this)` |
| `cmp<char>` | 0x004ABA90 | 0x0ABA90 | thiscall | `int cmp(this, PStringBase<char>* rhs, int case_sensitive)` |
| `compute_hash<char>` | 0x004FE440 | 0x0FE440 | thiscall | `unsigned int compute_hash(this)` |
| `eq<char>` | 0x004AC350 | 0x0AC350 | thiscall | `bool eq(this, PStringBase<char>* rhs, int case_sensitive)` |
| `find_substring<char>` | 0x00542EA0 | 0x142EA0 | thiscall | `int find_substring(this, PStringBase<char>* str)` |
| `replace<char>` | 0x00566D10 | 0x166D10 | thiscall | `int replace(this, search*, str*)` |
| `set<char>` | 0x004034C0 | 0x0034C0 | thiscall | `void set(this, const char* str)` |
| `set<wchar>` | 0x0055F580 | 0x15F580 | thiscall | `void set(this, const UInt16* str)` |
| `substring<char>` | 0x005AA260 | 0x1AA260 | thiscall | `PStringBase<char>* substring(this, result*, first, last)` |
| `to_spstring<wchar>` | 0x00546290 | 0x146290 | thiscall | `PStringBase<char>* to_spstring(this, result*, UInt16 codepage)` |
| `to_wpstring<char>` | 0x005571C0 | 0x1571C0 | thiscall | `PStringBase<UInt16>* to_wpstring(this, result*, UInt16 codepage)` |
| `trim<char>` | 0x0056F9A0 | 0x16F9A0 | thiscall | `void trim(this, int pre, int post, PStringBase<char> filter)` |
| `vsprintf<char>` | 0x00487480 | 0x087480 | thiscall | `int vsprintf(this, const char* fmt, char* args)` |

---

### AcClient.PStringBase\<T\> (top-level namespace)

| offset | # | field | C# type | notes |
|--------|---|-------|---------|-------|
| 0x00 | 1 | m_charbuffer | `PSRefBufferCharData<T>*` | points to raw char data block |

`PSRefBufferCharData<T>` = single field `fixed Int32 m_data[256]` (no ref-count header).

#### AcClient.PStringBase\<T\> globals (static data)

| name | VA | RVA | type |
|------|----|-----|------|
| `s_NullBuffer_w` (wchar) | 0x00818340 | 0x418340 | `PSRefBufferCharData<UInt16>**` |
| `s_NullBuffer` (char) | 0x00818344 | 0x418344 | `PStringBase<byte>*` |
| `null_string` (char) | 0x008183B4 | 0x4183B4 | `PStringBase<byte>*` |
| `null_string_w` (wchar) | 0x0083774C | 0x43774C | `PStringBase<UInt16>*` |
| `whitespace_string_w` (wchar) | 0x00837750 | 0x437750 | `PStringBase<UInt16>*` |

#### AcClient.PStringBase\<T\> methods (key subset)

| function | VA | RVA | conv | C++ signature |
|----------|----|-----|------|---------------|
| `__Ctor<wchar>` (from wchar array) | 0x00402730 | 0x002730 | thiscall | `void PStringBase<UInt16>::PStringBase(this, UInt16[])` |
| `__Ctor<char>` (from char array) | 0x00401340 | 0x001340 | thiscall | `void PStringBase<char>::PStringBase(this, char[])` |
| `__Dtor<wchar>` | 0x004011B0 | 0x0011B0 | thiscall | `void PStringBase<UInt16>::~PStringBase(this)` |
| `operator=<wchar>` | 0x00402070 | 0x002070 | thiscall | `PStringBase<UInt16>* operator=(this, const UInt16* rhs)` |
| `operator==<char>` | 0x00401920 | 0x001920 | thiscall | `bool operator==(this, PStringBase<char>* rhs)` |
| `operator==<wchar>` | 0x0042C8C0 | 0x02C8C0 | thiscall | `bool operator==(this, PStringBase<UInt16>* rhs)` |
| `operator!=<char>` | 0x00426520 | 0x026520 | thiscall | `bool operator!=(this, PStringBase<char>* rhs)` |
| `operator!=<wchar>` | 0x00494E10 | 0x094E10 | thiscall | `bool operator!=(this, PStringBase<UInt16>* rhs)` |
| `operator[]<wchar>` | 0x004075C0 | 0x0075C0 | thiscall | `const UInt16* operator[](this, unsigned int index)` |
| `operator+<char>` | 0x0040BBC0 | 0x00BBC0 | thiscall | `PStringBase<char>* operator+(this, result*, rhs*)` |
| `operator+<wchar>` | 0x004086C0 | 0x0086C0 | thiscall | `PStringBase<UInt16>* operator+(this, result*, rhs*)` |
| `operator+=<char>` | 0x004087D0 | 0x0087D0 | thiscall | `PStringBase<char>* operator+=(this, rhs*)` |
| `operator+=<wchar>` | 0x00408800 | 0x008800 | thiscall | `PStringBase<UInt16>* operator+=(this, rhs*)` |
| `Serialize<char>` | 0x00402400 | 0x002400 | thiscall | `void Serialize(this, Archive* io_archive)` |
| `SetAtIndex<char>` | 0x00408770 | 0x008770 | thiscall | `void SetAtIndex(this, unsigned int nIndex, char zCharacter)` |
| `SetAtIndex<wchar>` | 0x004089F0 | 0x0089F0 | thiscall | `void SetAtIndex(this, unsigned int nIndex, UInt16 zCharacter)` |
| `allocate<char>` | 0x00408D90 | 0x008D90 | thiscall | `bool allocate(this, unsigned int num_chars)` |
| `allocate<wchar>` | 0x00408EC0 | 0x008EC0 | thiscall | `bool allocate(this, unsigned int num_chars)` |
| `allocate_ref_buffer<char>` | 0x00401280 | 0x001280 | thiscall | `bool allocate_ref_buffer(this, unsigned int len)` |
| `allocate_ref_buffer<wchar>` | 0x004022D0 | 0x0022D0 | thiscall | `bool allocate_ref_buffer(this, unsigned int len)` |
| `append_int32<wchar>` | 0x0047B520 | 0x07B520 | thiscall | `void append_int32(this, int num)` |
| `append_n_chars<char>` | 0x00404EF0 | 0x004EF0 | thiscall | `void append_n_chars(this, const char* str, unsigned int count)` |
| `append_n_chars<wchar>` | 0x00402490 | 0x002490 | thiscall | `void append_n_chars(this, const UInt16* str, unsigned int count)` |
| `append_string<char>` | 0x004064E0 | 0x0064E0 | thiscall | `void append_string(this, PStringBase<char>* str)` |
| `append_string<wchar>` | 0x00402790 | 0x002790 | thiscall | `void append_string(this, PStringBase<UInt16>* str)` |
| `append_string<wchar ptr>` | 0x0040B8F0 | 0x00B8F0 | thiscall | `void append_string(this, const UInt16* str)` |
| `append_uint32<char>` | 0x0040F110 | 0x00F110 | thiscall | `void append_uint32(this, unsigned int num)` |
| `break_reference<char>` | 0x004080C0 | 0x0080C0 | thiscall | `void break_reference(this)` |
| `break_reference<wchar>` | 0x00408390 | 0x008390 | thiscall | `void break_reference(this)` |
| `clear<char>` | 0x00404CD0 | 0x004CD0 | thiscall | `void clear(this)` |
| `clear<wchar>` | 0x0040B220 | 0x00B220 | thiscall | `void clear(this)` |
| `cmp<char>` | 0x00404B40 | 0x004B40 | thiscall | `int cmp(this, PStringBase<char>* rhs, bool case_sensitive)` |
| `eq<char>` | 0x00404D20 | 0x004D20 | thiscall | `bool eq(this, PStringBase<char>* rhs, bool case_sensitive)` |
| `find_substring<char>` | 0x00404D40 | 0x004D40 | thiscall | `int find_substring(this, PStringBase<char>* str)` |
| `hash<char>` | 0x004134B0 | 0x0134B0 | thiscall | `unsigned int hash(this)` |
| `replace<char>` | 0x004053A0 | 0x0053A0 | thiscall | `int replace(this, search*, str*)` |
| `replace<wchar>` | 0x0040D870 | 0x00D870 | thiscall | `int replace(this, search*, str*)` |
| `set<char>(PStringBase)` | 0x00401700 | 0x001700 | thiscall | `void set(this, PStringBase<char>* str)` |
| `set<char>(c-str)` | 0x00405000 | 0x005000 | thiscall | `void set(this, const char* str)` |
| `set<wchar>` | 0x00407E40 | 0x007E40 | thiscall | `void set(this, const UInt16* str)` |
| `substring<char>` | 0x00404F80 | 0x004F80 | thiscall | `PStringBase<char>* substring(this, result*, first, last)` |
| `to_int32<char>` | 0x00429A50 | 0x029A50 | thiscall | `int to_int32(this)` |
| `to_spstring<wchar>` | 0x00408FD0 | 0x008FD0 | thiscall | `PStringBase<char>* to_spstring(this, result*, UInt16 codepage)` |
| `to_uint32<char>` | 0x00404D70 | 0x004D70 | thiscall | `unsigned int to_uint32(this)` |
| `to_uint32<wchar>` | 0x00478B80 | 0x078B80 | thiscall | `unsigned int to_uint32(this)` |
| `to_wpstring<char>` | 0x00403350 | 0x003350 | thiscall | `PStringBase<UInt16>* to_wpstring(this, result*, UInt16 codepage)` |
| `trim<char>` | 0x00435720 | 0x035720 | thiscall | `void trim(this, bool pre, bool post, PStringBase<char> filter)` |
| `vsprintf<char>` | 0x00402390 | 0x002390 | thiscall | `int vsprintf(this, const char* fmt, char* args)` |
| `vsprintf<wchar>` | 0x00402520 | 0x002520 | thiscall | `int vsprintf(this, const UInt16* fmt, char* args)` |

#### CaseInsensitiveStringBase\<T\> functions

| function | VA | RVA | conv | C++ signature |
|----------|----|-----|------|---------------|
| `case_insensitive_hash<wchar>` | 0x00407680 | 0x007680 | thiscall | `unsigned int CaseInsensitiveStringBase<PStringBase<UInt16>>::case_insensitive_hash(this)` |
| `case_insensitive_hash<char>` | 0x0041AA50 | 0x01AA50 | thiscall | `unsigned int CaseInsensitiveStringBase<PStringBase<char>>::case_insensitive_hash(this)` |

---

## Notes / gotchas

- **HashBaseData field 0 oddity**: The C# field named `vfptr` at offset 0 is typed `T` (not a pointer to a vtable struct). Chorizite annotates "don't ask." In practice the real vtable pointer is stored there when the object is freshly allocated; the C++ code overlays it with the id/key in some instantiations. When walking `CObjectMaint`'s object table, treat `vfptr` as opaque -- use `id` (field 3) and `hash_next` (field 2) only.
- **Two PStringBase families**: `AC1Legacy.PStringBase` (ref-counted via `PSRefBuffer`, `m_buffer` field) and `AcClient.PStringBase` (raw buffer pointer `m_charbuffer`, no ref-count header). These are NOT interchangeable; check which namespace the containing struct uses before reading string data.
- **Null-buffer globals**: Both families expose `s_NullBuffer` / `s_NullBuffer_w` globals that point to the empty-string sentinels. Dereferencing a PStringBase with m_buffer == *s_NullBuffer is the canonical "empty string" check.
- **SmartArray m_sizeAndDeallocate**: High bits encode allocated capacity; low bit(s) encode whether the array owns its buffer. Do not use raw value as a count.
- **AC1Legacy.PSRefBuffer m_data is `fixed Int32[128]`**: 512 bytes of inline storage regardless of actual string length -- do NOT assume string data fits; `m_len` is authoritative. Strings longer than 511 chars spill to heap.
- **PStringBase functions duplicated in `TheseWork` inner struct**: The file contains a `TheseWork` struct that re-declares many of the same function pointers as static delegates with identical addresses. These are alternative binding forms for the same functions; not additional functions.
