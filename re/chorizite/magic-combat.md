# Magic & Combat System -- RE Reference

Struct fields, function VAs/RVAs, enums for the magic and combat subsystems of acclient.exe (fixed base 0x400000, no ASLR).

Source: `Chorizite.NativeClientBootstrapper/AcClient/Magic.cs`, `Chorizite.NativeClientBootstrapper/AcClient/Combat.cs`

---

## Globals

| name | VA | RVA | type |
|---|---|---|---|
| ClientMagicSystem::s_pMagicSystem | 0x0087144C | 0x47144C | ClientMagicSystem* |
| ClientMagicSystem::targetingSpell | 0x00871450 | 0x471450 | UInt32 |
| ClientMagicSystem::s_NullColor | 0x00871460 | 0x471460 | RGBAColor |
| ClientCombatSystem::s_pCombatSystem | 0x0087166C | 0x47166C | ClientCombatSystem* |

---

## struct ClientMagicSystem

Fields (declared order):

| # | field | C# type | C++ type | notes |
|---|---|---|---|---|
| 0 | a0 | ClientSystem | ClientSystem | base |
| 1 | m_cTurbineRefCount | Turbine_RefCount | Turbine_RefCount | |
| 2 | spellTable | CSpellTable* | CSpellTable* | |
| 3 | spellComponentTable | SpellComponentTable* | SpellComponentTable* | |
| 4 | selectedSpell | UInt32 | unsigned int | |
| 5 | m_hashSpellIconTable | HashTable\<UInt32, PTR\<Graphic\>\> | HashTable\<unsigned int, Graphic*, 1\> | |
| 6 | m_hashSpellComponentIconTable | HashTable\<UInt32, PTR\<Graphic\>\> | HashTable\<unsigned int, Graphic*, 1\> | |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

### ClientMagicSystem functions

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| GetSpellComponentTable | 0x00567C10 | 0x167C10 | thiscall | SpellComponentTable* GetSpellComponentTable() |
| InqSpellBase | 0x00567EB0 | 0x167EB0 | thiscall | bool InqSpellBase(unsigned int _spellID, CSpellBase* _spellBase) |
| Handle_Magic__RemoveMultipleEnchantments | 0x005697D0 | 0x1697D0 | thiscall | unsigned int Handle_Magic__RemoveMultipleEnchantments(PackableList\<unsigned long\>* eidList, bool fNotify) |
| GetSpellDescription | 0x00567F60 | 0x167F60 | thiscall | PStringBase\<char\>* GetSpellDescription(PStringBase\<char\>* result, unsigned int _spellID) |
| __Ctor | 0x00569BD0 | 0x169BD0 | thiscall | void ClientMagicSystem() |
| OnEndCharacterSession | 0x00567CF0 | 0x167CF0 | thiscall | void OnEndCharacterSession() |
| QueryInterface | 0x0057D00 | (unverified -- VA only 5 hex digits; suspect typo in source) | thiscall | TResult* QueryInterface(TResult* result, Turbine_GUID* i_rcInterface, void** o_ppvInterface) |
| GetSpellName | 0x00567EF0 | 0x167EF0 | thiscall | PStringBase\<char\>* GetSpellName(PStringBase\<char\>* result, unsigned int _spellID) |
| GetSpellIcon | 0x00569990 | 0x169990 | thiscall | Graphic* GetSpellIcon(unsigned int _spellID) |
| Release | 0x00569DD0 | 0x169DD0 | thiscall | unsigned int Release() |
| Handle_Magic__RemoveSpell | 0x00568630 | 0x168630 | thiscall | unsigned int Handle_Magic__RemoveSpell(unsigned int spell_id) |
| NotifyOfEnchantmentRemoval | 0x00569460 | 0x169460 | thiscall | bool NotifyOfEnchantmentRemoval(unsigned int eid) |
| Handle_Magic__RemoveEnchantment | 0x005696F0 | 0x1696F0 | thiscall | unsigned int Handle_Magic__RemoveEnchantment(unsigned int eid, bool fNotify) |
| Handle_Magic__UpdateSpell | 0x00568590 | 0x168590 | thiscall | unsigned int Handle_Magic__UpdateSpell(unsigned int spell_id) |
| Handle_Magic__UpdateMultipleEnchantments | 0x00568780 | 0x168780 | thiscall | unsigned int Handle_Magic__UpdateMultipleEnchantments(PackableList\<Enchantment\>* list) |
| AddRef | 0x00509440 | 0x109440 | thiscall | unsigned int AddRef() |
| FreeHandsAndCastSpell | 0x00567C90 | 0x167C90 | thiscall | void FreeHandsAndCastSpell(unsigned int _spellID, unsigned int _targetID) |
| CompositeSpellComponentIcon | 0x005684C0 | 0x1684C0 | thiscall | void CompositeSpellComponentIcon(unsigned int _componentID, Graphic* icon) |
| CastSpell (static) | 0x00568DE0 | 0x168DE0 | cdecl | void CastSpell(unsigned int _spellID, bool _targetIsSelected) |
| Handle_Magic__DispelMultipleEnchantments | 0x005698C0 | 0x1698C0 | thiscall | unsigned int Handle_Magic__DispelMultipleEnchantments(PackableList\<unsigned long\>* eidList) |
| Handle_Magic__UpdateEnchantment | 0x005686D0 | 0x1686D0 | thiscall | unsigned int Handle_Magic__UpdateEnchantment(Enchantment* enchant) |
| Handle_Magic__PurgeBadEnchantments | 0x005688A0 | 0x1688A0 | thiscall | unsigned int Handle_Magic__PurgeBadEnchantments() |
| AreSpellComponentsRequired | 0x00568930 | 0x168930 | thiscall | bool AreSpellComponentsRequired() |
| Handle_Magic__PurgeEnchantments | 0x00568810 | 0x168810 | thiscall | unsigned int Handle_Magic__PurgeEnchantments() |
| GetMagicSystem (static) | 0x00567C00 | 0x167C00 | cdecl | ClientMagicSystem* GetMagicSystem() |
| OnShutdown | 0x00567C40 | 0x167C40 | thiscall | void OnShutdown() |
| ObjectCompatibleWithSpellTargetType (static) | 0x00567FD0 | 0x167FD0 | cdecl | bool ObjectCompatibleWithSpellTargetType(unsigned int _targetID, unsigned int _targetType, bool _quiet) |
| GetSpellComponentIcon | 0x00569A50 | 0x169A50 | thiscall | Graphic* GetSpellComponentIcon(unsigned int _componentID) |
| Handle_Magic__DispelEnchantment | 0x005698B0 | 0x1698B0 | thiscall | unsigned int Handle_Magic__DispelEnchantment(unsigned int eid) |
| CompositeSpellIcon | 0x005682F0 | 0x1682F0 | thiscall | void CompositeSpellIcon(unsigned int _spellID, Graphic* icon) |
| ObjectCompatibleWithSpell (static) | 0x005689D0 | 0x1689D0 | cdecl | bool ObjectCompatibleWithSpell(unsigned int _targetID, unsigned int _spellID, bool _quiet, bool _displayCastMessage) |
| GetAppropriateSpellFormula (static) | 0x00568AF0 | 0x168AF0 | cdecl | SpellFormula* GetAppropriateSpellFormula(SpellFormula* result, CSpellBase* sBase) |

---

## struct SpellBookPage

| # | field | C# type | C++ type | notes |
|---|---|---|---|---|
| 0 | a0 | PackObj | PackObj | base |
| 1 | _casting_likelihood | Single | float | |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

### SpellBookPage functions

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| Pack | 0x005CD180 | 0x1CD180 | thiscall | unsigned int Pack(void** addr, unsigned int size) |
| UnPack | 0x005CD1B0 | 0x1CD1B0 | thiscall | int UnPack(void** addr, unsigned int size) |

---

## struct CSpellBook

| # | field | C# type | C++ type | notes |
|---|---|---|---|---|
| 0 | a0 | PackObj | PackObj | base |
| 1 | _spellbook | PackableHashTable\<UInt32, SpellBookPage\> | PackableHashTable\<unsigned int, SpellBookPage\> | |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

### CSpellBook functions

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| __Ctor | 0x00596A80 | 0x196A80 | thiscall | void CSpellBook() |
| AddSpell | 0x00596790 | 0x196790 | thiscall | int AddSpell(const unsigned int newSpell, SpellBookPage* page) |
| Exists | 0x00596420 | 0x196420 | thiscall | int Exists(const unsigned int newSpell) |
| Prune | 0x005967E0 | 0x1967E0 | thiscall | void Prune() |
| RemoveSpell | 0x005967C0 | 0x1967C0 | thiscall | int RemoveSpell(const unsigned int newSpell, SpellBookPage* page) |
| TranscribeSpells | 0x00596470 | 0x196470 | thiscall | int TranscribeSpells(PackableList\<unsigned long\>* list) |
| UnPack | 0x00596AB0 | 0x196AB0 | thiscall | int UnPack(void** addr, unsigned int size) |

---

## struct Enchantment

| # | field | C# type | C++ type | notes |
|---|---|---|---|---|
| 0 | a0 | PackObj | PackObj | base |
| 1 | _id | UInt32 | unsigned int | enchantment id |
| 2 | m_SpellSetID | UInt32 | unsigned int | |
| 3 | _spell_category | UInt32 | unsigned int | |
| 4 | _power_level | int | int | |
| 5 | _start_time | Double | long double | |
| 6 | _duration | Double | long double | |
| 7 | _caster | UInt32 | unsigned int | object id |
| 8 | _degrade_modifier | Single | float | |
| 9 | _degrade_limit | Single | float | |
| 10 | _last_time_degraded | Double | long double | |
| 11 | _smod | StatMod | StatMod | embedded struct |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

### Enchantment functions

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| __Ctor (copy) | 0x004B8A00 | 0x0B8A00 | thiscall | void Enchantment(Enchantment* __that) |
| __Ctor (from spid) | 0x005CBE30 | 0x1CBE30 | thiscall | void Enchantment(const unsigned int spid) |
| __Ctor (default) | 0x005CBDD0 | 0x1CBDD0 | thiscall | void Enchantment() |
| AffectsAttackSkills | 0x005CBD10 | 0x1CBD10 | thiscall | int AffectsAttackSkills(unsigned int key) |
| AffectsDefenseSkills | 0x005CBD60 | 0x1CBD60 | thiscall | int AffectsDefenseSkills(unsigned int key) |
| Duel | 0x005CBC10 | 0x1CBC10 | thiscall | int Duel(Enchantment* challenger) |
| Enchant (float) | 0x005CBC40 | 0x1CBC40 | thiscall | int Enchant(float* value) |
| Enchant (quality) | 0x005CBC80 | 0x1CBC80 | thiscall | int Enchant(EnchantedQualityDetails* value) |
| GetPackSize | 0x005CBCF0 | 0x1CBCF0 | thiscall | unsigned int GetPackSize() |
| Pack | 0x005CBEA0 | 0x1CBEA0 | thiscall | unsigned int Pack(void** addr, unsigned int size) |
| UnPack | 0x005CBF70 | 0x1CBF70 | thiscall | int UnPack(void** addr, unsigned int size) |

---

## struct CEnchantmentRegistry

| # | field | C# type | C++ type | notes |
|---|---|---|---|---|
| 0 | a0 | PackObj | PackObj | base |
| 1 | _mult_list | PackableList\<Enchantment\>* | PackableList\<Enchantment\>* | multiplicative list |
| 2 | _add_list | PackableList\<Enchantment\>* | PackableList\<Enchantment\>* | additive list |
| 3 | _cooldown_list | PackableList\<Enchantment\>* | PackableList\<Enchantment\>* | cooldown list |
| 4 | _vitae | Enchantment* | Enchantment* | vitae penalty |
| 5 | m_cHelpfulEnchantments | UInt32 | unsigned int | count |
| 6 | m_cHarmfulEnchantments | UInt32 | unsigned int | count |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

### CEnchantmentRegistry functions

Unverified (0xDEADBEEF) functions omitted from table; see Notes section for candidate list.

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| __Ctor | 0x00594820 | 0x194820 | thiscall | void CEnchantmentRegistry() |
| Clear | 0x00594840 | 0x194840 | thiscall | void Clear() |
| Enchant (float list) | 0x005949C0 | 0x1949C0 | thiscall | int Enchant(PackableList\<Enchantment\>* affecting, float* val) |
| Enchant (quality list) | 0x005949F0 | 0x1949F0 | thiscall | int Enchant(PackableList\<Enchantment\>* affecting, EnchantedQualityDetails* val) |
| EnchantFloat | 0x00595820 | 0x195820 | thiscall | int EnchantFloat(unsigned int stype, long double* val) |
| EnchantInt | 0x00595710 | 0x195710 | thiscall | int EnchantInt(unsigned int stype, int* val, int allow_negative) |
| EnchantSkill | 0x00595620 | 0x195620 | thiscall | int EnchantSkill(unsigned int stype, int* val) |
| GetEnchantmentsInEffect | 0x005953B0 | 0x1953B0 | thiscall | int GetEnchantmentsInEffect(PackableList\<Enchantment\>* retval) |
| GetFloatEnchantmentDetails | 0x00595900 | 0x195900 | thiscall | int GetFloatEnchantmentDetails(unsigned int stype, EnchantedQualityDetails* val) |
| GetVitaeValue | 0x00594790 | 0x194790 | thiscall | float GetVitaeValue() |
| InqVitae | 0x00594770 | 0x194770 | thiscall | int InqVitae(Enchantment* vitae) |
| IsEnchanted | 0x00594DF0 | 0x194DF0 | thiscall | int IsEnchanted(const unsigned int spell) |
| IsEnchantmentInList | 0x00594A70 | 0x194A70 | thiscall | int IsEnchantmentInList(const unsigned int spell, PackableList\<Enchantment\>* list) |
| Pack | 0x005948F0 | 0x1948F0 | thiscall | unsigned int Pack(void** addr, unsigned int size) |
| PurgeBadEnchantmentList | 0x00595B80 | 0x195B80 | thiscall | int PurgeBadEnchantmentList(PackableList\<Enchantment\>* list) |
| PurgeBadEnchantments | 0x00595C70 | 0x195C70 | thiscall | int PurgeBadEnchantments() |
| PurgeEnchantmentList | 0x00595AC0 | 0x195AC0 | thiscall | int PurgeEnchantmentList(PackableList\<Enchantment\>* list) |
| PurgeEnchantments | 0x00595C50 | 0x195C50 | thiscall | int PurgeEnchantments() |
| RemoveEnchantments | 0x005959B0 | 0x1959B0 | thiscall | int RemoveEnchantments(PackableList\<unsigned long\>* to_remove) |
| ReplaceEnchantmentInList | 0x00594A20 | 0x194A20 | thiscall | int ReplaceEnchantmentInList(Enchantment* new_guy, PackableList\<Enchantment\>* list) |
| UnPack | 0x00594E60 | 0x194E60 | thiscall | int UnPack(void** addr, unsigned int size) |
| UpdateEnchantmentList | 0x00594DC0 | 0x194DC0 | thiscall | int UpdateEnchantmentList(PackableList\<Enchantment\>* to_update_list) |
| UpdateVitae | 0x00594890 | 0x194890 | thiscall | int UpdateVitae(Enchantment* vitae) |
| pack_size | 0x005947B0 | 0x1947B0 | thiscall | unsigned int pack_size() |

---

## struct CSpellTable

| # | field | C# type | C++ type | notes |
|---|---|---|---|---|
| 0 | a0 | SerializeUsingPackDBObj | SerializeUsingPackDBObj | base |
| 1 | _spellBaseHash | PackableHashTable\<UInt32, CSpellBase\> | PackableHashTable\<unsigned int, CSpellBase\> | spell definitions |
| 2 | m_SpellSetHash | PHashTable\<UInt32, SpellSet\> | PHashTable\<unsigned int, SpellSet\> | spell set definitions |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

### CSpellTable functions

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| __Ctor | 0x005993E0 | 0x1993E0 | thiscall | void CSpellTable(IDClass\<_tagDataID,32,0\> did) |
| Allocator (static) | 0x0058B700 | 0x18B700 | cdecl | DBObj* Allocator() |
| GetSpellBase | 0x00594980 | 0x194980 | thiscall | CSpellBase* GetSpellBase(const unsigned int key) |
| GetSubDataIDs | 0x005986E0 | 0x1986E0 | thiscall | void GetSubDataIDs(QualifiedDataIDArray* id_array) |
| InqSpellBase | 0x00567E50 | 0x167E50 | thiscall | int InqSpellBase(const unsigned int key, CSpellBase* sbase) |
| Pack | 0x00598450 | 0x198450 | thiscall | unsigned int Pack(void** addr, unsigned int size) |
| UnPack | 0x005984C0 | 0x1984C0 | thiscall | int UnPack(void** addr, unsigned int size) |

---

## struct CSpellBase

| # | field | C# type | C++ type | notes |
|---|---|---|---|---|
| 0 | a0 | PackObj | PackObj | base |
| 1 | _name | PStringBase\<byte\> | PStringBase\<char\> | |
| 2 | _desc | PStringBase\<byte\> | PStringBase\<char\> | |
| 3 | _school | UInt32 | unsigned int | magic school enum |
| 4 | _iconID | UInt32 | unsigned int | DAT icon id |
| 5 | _category | UInt32 | unsigned int | |
| 6 | _bitfield | UInt32 | unsigned int | SpellIndex flags |
| 7 | _base_mana | int | int | |
| 8 | _mana_mod | int | int | |
| 9 | _base_range_constant | Single | float | |
| 10 | _base_range_mod | Single | float | |
| 11 | _power | int | int | |
| 12 | _spell_economy_mod | Single | float | |
| 13 | _formula_version | UInt32 | unsigned int | |
| 14 | _component_loss | Single | float | |
| 15 | _formula | SpellFormula | SpellFormula | embedded |
| 16 | _caster_effect | PScriptType | PScriptType | |
| 17 | _target_effect | PScriptType | PScriptType | |
| 18 | _fizzle_effect | PScriptType | PScriptType | |
| 19 | _recovery_interval | Double | long double | |
| 20 | _recovery_amount | Single | float | |
| 21 | _display_order | int | int | |
| 22 | _non_component_target_type | UInt32 | unsigned int | |
| 23 | _meta_spell | MetaSpell | MetaSpell | embedded; holds SpellType + Spell* |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

### CSpellBase functions

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| __Ctor (copy) | 0x00597CD0 | 0x197CD0 | thiscall | void CSpellBase(CSpellBase* from) |
| __Ctor (default) | 0x0048B420 | 0x08B420 | thiscall | void CSpellBase() |
| operator= | 0x005979D0 | 0x1979D0 | thiscall | CSpellBase& operator=(CSpellBase const&) |
| InqCustomizedSpellFormula | 0x00597F70 | 0x197F70 | thiscall | SpellFormula* InqCustomizedSpellFormula(SpellFormula* result, PStringBase\<char\>* account_name) |
| InqDescription | 0x00597DB0 | 0x197DB0 | thiscall | PStringBase\<char\>* InqDescription(PStringBase\<char\>* result) |
| InqDuration | 0x005979A0 | 0x1979A0 | thiscall | long double InqDuration() |
| InqScarabOnlyFormula | 0x00597FC0 | 0x197FC0 | thiscall | SpellFormula* InqScarabOnlyFormula(SpellFormula* result) |
| InqSkillForSpell | 0x00597950 | 0x197950 | thiscall | unsigned int InqSkillForSpell() |
| InqSpellFormula | 0x00597E20 | 0x197E20 | thiscall | SpellFormula* InqSpellFormula(SpellFormula* result) |
| InqSpellLevelByRoughHeuristic | 0x005981D0 | 0x1981D0 | thiscall | unsigned int InqSpellLevelByRoughHeuristic() |
| InqTargetType | 0x005981A0 | 0x1981A0 | thiscall | unsigned int InqTargetType() |
| IsUntargeted | 0x00598410 | 0x198410 | thiscall | int IsUntargeted() |
| Pack | 0x00597B70 | 0x197B70 | thiscall | unsigned int Pack(void** addr, unsigned int size) |
| SchoolEnumToName (static) | 0x00598370 | 0x198370 | cdecl | PStringBase\<char\>* SchoolEnumToName(PStringBase\<char\>* result, const unsigned int school) |
| UnPack | 0x00598200 | 0x198200 | thiscall | int UnPack(void** addr, unsigned int size) |
| packed_size | 0x00597B00 | 0x197B00 | thiscall | unsigned int packed_size() |

---

## struct SpellFormula

Fixed-size component array; contains the 8-slot formula used to cast a spell.

| # | field | C# type | C++ type | notes |
|---|---|---|---|---|
| 0 | PackObj | PackObj | PackObj | base |
| 1 | _comps | fixed UInt32[8] | unsigned int[8] | component IDs |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

### SpellFormula functions

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| Complete | 0x005BD950 | 0x1BD950 | thiscall | int Complete() |
| Decrypt | 0x005BDAC0 | 0x1BDAC0 | thiscall | int Decrypt(const unsigned int key) |
| FindMostPowerfulPowerComponent | 0x005BDA20 | 0x1BDA20 | thiscall | unsigned int FindMostPowerfulPowerComponent(unsigned int* power_lvl) |
| GetNumSpellComponents | 0x005BD990 | 0x1BD990 | thiscall | int GetNumSpellComponents() |
| GetPowerLevelOfPowerComponent | 0x005BDA10 | 0x1BDA10 | thiscall | unsigned int GetPowerLevelOfPowerComponent() |
| GetTargetingType | 0x005BD9E0 | 0x1BD9E0 | thiscall | unsigned int GetTargetingType() |
| Pack | 0x005BDB30 | 0x1BDB30 | thiscall | unsigned int Pack(void** addr, unsigned int size) |
| RandomizeForName | 0x005BE120 | 0x1BE120 | thiscall | int RandomizeForName(PStringBase\<char\>* account_name, const int spell_version) |
| RandomizeVersion1 | 0x005BDC40 | 0x1BDC40 | thiscall | int RandomizeVersion1(PStringBase\<char\>* account_name) |
| RandomizeVersion2 | 0x005BDE10 | 0x1BDE10 | thiscall | int RandomizeVersion2(PStringBase\<char\>* account_name) |
| RandomizeVersion3 | 0x005BDEF0 | 0x1BDEF0 | thiscall | int RandomizeVersion3(PStringBase\<char\>* account_name) |
| SetComponent | 0x005BD970 | 0x1BD970 | thiscall | int SetComponent(const int num, const unsigned int comp) |
| UnPack | 0x005BDBB0 | 0x1BDBB0 | thiscall | int UnPack(void** addr, unsigned int size) |

---

## struct MetaSpell

| # | field | C# type | C++ type | notes |
|---|---|---|---|---|
| 0 | PackObj | PackObj | PackObj | base |
| 1 | _sp_type | SpellType | SpellType | enum |
| 2 | _spell | Spell* | Spell* | polymorphic spell object |

All MetaSpell functions have VA = 0xDEADBEEF (unverified). Candidate .text addresses from source comments:

| function | candidates (unverified) |
|---|---|
| __Ctor | .text:00598770 |
| InqDuration | .text:00598790 |
| Pack | .text:005987B0 |
| UnPack | .text:00598810 |
| __Dtor | .text:005988F0 |
| operator= | .text:00598920 |
| __vecDelDtor | .text:00598980 |

---

## struct Spell

Base class for polymorphic spell objects (Enchantment-type, Projectile, etc.).

| # | field | C# type | C++ type | notes |
|---|---|---|---|---|
| 0 | a0 | PackObj | PackObj | base |
| 1 | _spell_id | UInt32 | unsigned int | |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

### Spell functions

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| operator= | 0x00599700 | 0x199700 | thiscall | virtual Spell& operator=(Spell const&) |
| BuildSpell (static) | 0x00599540 | 0x199540 | cdecl | Spell* BuildSpell(SpellType sp_type) |

Unverified (0xDEADBEEF): __Ctor (.text:00598880), InqDuration (.text:00598890), Pack (.text:005988A0), UnPack (.text:005988C0).

---

## struct SpellSet

| # | field | C# type | C++ type | notes |
|---|---|---|---|---|
| 0 | a0 | PackObj | PackObj | base |
| 1 | m_countTiers | PList\<SpellSetTierList\> | PList\<SpellSetTierList\> | |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

### SpellSet functions

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| __Ctor | 0x00598F20 | 0x198F20 | thiscall | void SpellSet() |
| GetPackSize | 0x005BE240 | 0x1BE240 | thiscall | unsigned int GetPackSize() |
| Pack | 0x005BE260 | 0x1BE260 | thiscall | unsigned int Pack(void** addr, unsigned int size) |
| UnPack | 0x005BE290 | 0x1BE290 | thiscall | int UnPack(void** addr, unsigned int size) |

---

## struct SpellSetTierList

| # | field | C# type | C++ type | notes |
|---|---|---|---|---|
| 0 | a0 | PackObj | PackObj | base |
| 1 | m_PieceCount | UInt32 | unsigned int | armor piece count threshold |
| 2 | m_SpellList | PList\<UInt32\> | PList\<unsigned int\> | spell ids activated at this tier |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

### SpellSetTierList functions

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| __Ctor (copy) | 0x005BE2C0 | 0x1BE2C0 | thiscall | void SpellSetTierList(SpellSetTierList* from) |
| GetPackSize | 0x005BE1A0 | 0x1BE1A0 | thiscall | unsigned int GetPackSize() |
| Pack | 0x005BE1C0 | 0x1BE1C0 | thiscall | unsigned int Pack(void** addr, unsigned int size) |
| UnPack | 0x005BE200 | 0x1BE200 | thiscall | int UnPack(void** addr, unsigned int size) |

---

## struct gmSpellcastingUI

Accessed via `GlobalEventHandler.geh->ResolveHandler(5100110)`.

| # | field | C# type | C++ type | notes |
|---|---|---|---|---|
| 0 | a0 | UIElement_Field | UIElement_Field | base |
| 1 | a1 | gmNoticeHandler | gmNoticeHandler | base |
| 2 | m_spellcastPanel | UIElement_Panel* | UIElement_Panel* | |
| 3 | m_spellName | UIElement_Text* | UIElement_Text* | |
| 4 | m_spellcastButton | UIElement_Button* | UIElement_Button* | |
| 5 | m_endowmentIcon | UIElement* | UIElement* | |
| 6 | m_endowmentIcon_Overlay | UIElement* | UIElement* | |
| 7 | m_endowmentIcon_Underlay | UIElement* | UIElement* | |
| 8 | m_endowmentIcon_Selected | UIElement* | UIElement* | |
| 9 | m_spellcastBackground | UIElement* | UIElement* | |
| 10 | m_endowmentPresent | sbyte | signed char | |
| 11 | m_endowmentItemID | UInt32 | unsigned int | |
| 12 | m_endowmentSpellID | UInt32 | unsigned int | |
| 13 | m_subMenus | int | int | declared as int; actual layout is 7x SpellCastSubMenu (commented out) |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

### gmSpellcastingUI functions

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| __Ctor | 0x004C6830 | 0x0C6830 | thiscall | void gmSpellcastingUI(LayoutDesc* _layout, ElementDesc* _full_desc) |
| AddSpellShortcut | 0x004C7F10 | 0x0C7F10 | thiscall | void AddSpellShortcut(unsigned int i_spellID, int _pos, bool allowReplace) |
| Cast | 0x004C6C40 | 0x0C6C40 | thiscall | void Cast() |
| Create (static) | 0x004C6BF0 | 0x0C6BF0 | cdecl | UIElement* Create(LayoutDesc* _layout, ElementDesc* _full_desc) |
| DynamicCast | 0x004C6650 | 0x0C6650 | thiscall | UIElement* DynamicCast(unsigned int i_eType) |
| GetNextTabID | 0x004C6400 | 0x0C6400 | thiscall | unsigned int GetNextTabID(unsigned int _id) |
| GetOpenSubMenuIndex | 0x004C6500 | 0x0C6500 | thiscall | int GetOpenSubMenuIndex() |
| GetPrevTabID | 0x004C6480 | 0x0C6480 | thiscall | unsigned int GetPrevTabID(unsigned int _id) |
| GetUIElementType | 0x004C6670 | 0x0C6670 | thiscall | unsigned int GetUIElementType() |
| HandleDropRelease | 0x004C8520 | 0x0C8520 | thiscall | void HandleDropRelease(UIElementMessageInfo* i_rMsg) |
| ListenToElementMessage | 0x004C86A0 | 0x0C86A0 | thiscall | UIElementMessageListenResult ListenToElementMessage(UIElementMessageInfo* i_rMsg) |
| PostInit | 0x004C68F0 | 0x0C68F0 | thiscall | void PostInit() |
| RecvNotice_AddSpellShortcut | 0x004C8660 | 0x0C8660 | thiscall | void RecvNotice_AddSpellShortcut(unsigned int i_spellID) |
| RecvNotice_CastCurrentSpell | 0x004C6FF0 | 0x0C6FF0 | thiscall | void RecvNotice_CastCurrentSpell() |
| RecvNotice_CastQuickslotSpell | 0x004C84A0 | 0x0C84A0 | thiscall | void RecvNotice_CastQuickslotSpell(int i_slot) |
| RecvNotice_FirstSpellSelection | 0x004C8390 | 0x0C8390 | thiscall | void RecvNotice_FirstSpellSelection() |
| RecvNotice_FirstSpellTab | 0x004C8330 | 0x0C8330 | thiscall | void RecvNotice_FirstSpellTab() |
| RecvNotice_ItemListBeginDrag | 0x004C7F50 | 0x0C7F50 | thiscall | void RecvNotice_ItemListBeginDrag(UIElement* i_itemList, int i_slotNum) |
| RecvNotice_LastSpellSelection | 0x004C8410 | 0x0C8410 | thiscall | void RecvNotice_LastSpellSelection() |
| RecvNotice_LastSpellTab | 0x004C8360 | 0x0C8360 | thiscall | void RecvNotice_LastSpellTab() |
| RecvNotice_NextSpellSelection | 0x004C8050 | 0x0C8050 | thiscall | void RecvNotice_NextSpellSelection() |
| RecvNotice_NextSpellTab | 0x004C7FD0 | 0x0C7FD0 | thiscall | void RecvNotice_NextSpellTab() |
| RecvNotice_PlayerDescReceived | 0x004C7590 | 0x0C7590 | thiscall | void RecvNotice_PlayerDescReceived(CACQualities* i_playerDesc, CPlayerModule* i_playerModule) |
| RecvNotice_PrevSpellSelection | 0x004C81C0 | 0x0C81C0 | thiscall | void RecvNotice_PrevSpellSelection() |
| RecvNotice_PrevSpellTab | 0x004C8010 | 0x0C8010 | thiscall | void RecvNotice_PrevSpellTab() |
| RecvNotice_RemoveSpellShortcut | 0x004C75C0 | 0x0C75C0 | thiscall | void RecvNotice_RemoveSpellShortcut(unsigned int i_spellID) |
| RecvNotice_SelectionChanged | 0x004C7E60 | 0x0C7E60 | thiscall | void RecvNotice_SelectionChanged() |
| RecvNotice_ServerSaysMoveItem | 0x004C7EC0 | 0x0C7EC0 | thiscall | void RecvNotice_ServerSaysMoveItem(7x uint + int args) |
| RecvNotice_SetCombatMode | 0x004C7E70 | 0x0C7E70 | thiscall | void RecvNotice_SetCombatMode(COMBAT_MODE i_eCombatMode) |
| RecvNotice_SpellRemoved | 0x004C75F0 | 0x0C75F0 | thiscall | void RecvNotice_SpellRemoved(unsigned int i_eSpellID) |
| Register (static) | 0x004C6C20 | 0x0C6C20 | cdecl | void Register() |
| UpdateCastButtonTooltip | 0x004C7620 | 0x0C7620 | thiscall | void UpdateCastButtonTooltip() |
| UpdateEndowmentIcon | 0x004C6D10 | 0x0C6D10 | thiscall | void UpdateEndowmentIcon() |

---

## struct SpellCastSubMenu

| # | field | C# type | C++ type | notes |
|---|---|---|---|---|
| 0 | a0 | ItemListDragHandler | ItemListDragHandler | base |
| 1 | m_spellItemList | UIElement_ItemList* | UIElement_ItemList* | |
| 2 | m_spellTabElement | UIElement* | UIElement* | |
| 3 | m_selectedSpellID | UInt32 | unsigned int | |
| 4 | m_numSpells | UInt32 | unsigned int | |
| 5 | m_tabIndex | int | int | |
| 6 | m_endowmentSelected | Byte | bool | |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

### SpellCastSubMenu functions

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| SelectSpellFromIndex | 0x004C6780 | 0x0C6780 | thiscall | bool SelectSpellFromIndex(int index) |
| UpdateShortcutOverlays | 0x004C67D0 | 0x0C67D0 | thiscall | void UpdateShortcutOverlays() |
| RemoveSpellFromPlayerModule | 0x004C7000 | 0x0C7000 | thiscall | void RemoveSpellFromPlayerModule(unsigned int _spellID) |
| AddSpellToPlayerModule | 0x004C70B0 | 0x0C70B0 | thiscall | void AddSpellToPlayerModule(unsigned int _spellID, unsigned int _pos) |
| UpdateFromPlayerModule | 0x004C7160 | 0x0C7160 | thiscall | void UpdateFromPlayerModule() |
| RemoveSpellFromMenu | 0x004C74E0 | 0x0C74E0 | thiscall | int RemoveSpellFromMenu(unsigned int _spellID) |
| OnItemListDragOver | 0x004C6580 | 0x0C6580 | thiscall | bool OnItemListDragOver(UIElement_UIItem* _catchElement, unsigned int _dropItemID, unsigned int _dropSpellID, DropItemFlags _dropFlags) |
| SetSelected | 0x004C66F0 | 0x0C66F0 | thiscall | void SetSelected(unsigned int _selectedSpellID) |
| AddFavorite | 0x004C7C50 | 0x0C7C50 | thiscall | void AddFavorite(unsigned int _spellID, int _pos, bool allowReplace) |
| Init | 0x004C6680 | 0x0C6680 | thiscall | void Init(UIElement* parent, unsigned int elementID, unsigned int tabID, int index) |

---

## struct ComponentTracker

Tracks spell components (reagents) in player inventory by class/type.

| # | field | C# type | C++ type | notes |
|---|---|---|---|---|
| 0 | spellComponentTable | SpellComponentTable* | SpellComponentTable* | |
| 1 | componentLists_0..6 | DLList\<ComponentData\>* x7 | DLList\<ComponentData\>* | one per SpellComponentCategory (0-6) |
| 7 | objectIDHash | HashTable\<UInt32, UInt32\> | HashTable\<unsigned int, unsigned int, 0\> | objectID -> classID |
| 8 | classIDHash | HashSet\<UInt32\> | HashSet\<unsigned int\> | |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

### ComponentTracker functions

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| __Ctor | 0x005875A0 | 0x1875A0 | thiscall | void ComponentTracker(SpellComponentTable* _spellComponentTable) |
| AddComponent | 0x00587850 | 0x187850 | thiscall | void AddComponent(ACCWeenieObject* _weenObj) |
| ComponentIsOwned | 0x005872B0 | 0x1872B0 | thiscall | int ComponentIsOwned(IDClass\<_tagDataID,32,0\> _classID) |
| DetermineComponentCategory | 0x00586D80 | 0x186D80 | thiscall | SpellComponentCategory DetermineComponentCategory(IDClass\<_tagDataID,32,0\> wcid) |
| GetCompNameFromWCID | 0x00586EC0 | 0x186EC0 | thiscall | void GetCompNameFromWCID(IDClass\<_tagDataID,32,0\> wcid, PStringBase\<char\>* name) |
| GetNumComponent | 0x00586E10 | 0x186E10 | thiscall | void GetNumComponent(IDClass\<_tagDataID,32,0\> wcid, int* num) |
| InsertNewComponentData | 0x005877F0 | 0x1877F0 | thiscall | void InsertNewComponentData(ACCWeenieObject* _weenObj, DLList\<ComponentData\>* _list, ComponentData* _after) |
| ObjectIsOwnedComponent | 0x00587010 | 0x187010 | thiscall | int ObjectIsOwnedComponent(unsigned int _objectID, IDClass\<_tagDataID,32,0\>* _classID) |
| RemoveComponent | 0x00587980 | 0x187980 | thiscall | void RemoveComponent(ACCWeenieObject* _weenObj) |
| UpdateComponent | 0x00587C10 | 0x187C10 | thiscall | void UpdateComponent(ACCWeenieObject* _weenObj, ComponentTrackerUpdate* _change) |
| UpdateComponentStackSize | 0x00587610 | 0x187610 | thiscall | void UpdateComponentStackSize(ACCWeenieObject* _weenObj, ComponentTrackerUpdate* _change) |

---

## struct ComponentData

Per-class reagent data node in the ComponentTracker DLLists.

| # | field | C# type | C++ type | notes |
|---|---|---|---|---|
| 0 | a0 | DLListData | DLListData | list node base |
| 1 | classID | UInt32 | unsigned int | spell component class id |
| 2 | componentName | PStringBase\<char\> | PStringBase\<char\> | |
| 3 | componentIconID | UInt32 | unsigned int | DAT icon id |
| 4 | objects | HashTable\<UInt32, UInt32\> | HashTable\<unsigned int, unsigned int, 0\> | objectID -> (value) |
| 5 | numItems | UInt32 | unsigned int | total stack count |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

### ComponentData functions

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| __Ctor | 0x00587660 | 0x187660 | thiscall | void ComponentData(ACCWeenieObject* _weenObj) |
| AddItem | 0x00587440 | 0x187440 | thiscall | void AddItem(ACCWeenieObject* _weenObj) |
| GetFirstObjectID | 0x00586D60 | 0x186D60 | thiscall | unsigned int GetFirstObjectID() |
| RemoveItem | 0x005874B0 | 0x1874B0 | thiscall | void RemoveItem(ACCWeenieObject* _weenObj) |
| UpdateStackSize | 0x00587500 | 0x187500 | thiscall | void UpdateStackSize(ACCWeenieObject* _weenObj, ComponentTrackerUpdate* _change) |

---

## struct SpellComponentTable

| # | field | C# type | C++ type | notes |
|---|---|---|---|---|
| 0 | a0 | SerializeUsingPackDBObj | SerializeUsingPackDBObj | base |
| 1 | _spellComponentBaseHash | PackableHashTable\<UInt32, SpellComponentBase\> | PackableHashTable\<unsigned int, SpellComponentBase\> | |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

### SpellComponentTable functions

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| __Ctor | 0x005BD840 | 0x1BD840 | thiscall | void SpellComponentTable(IDClass\<_tagDataID,32,0\> did) |
| Allocator (static) | 0x0058B730 | 0x18B730 | cdecl | DBObj* Allocator() |
| GetSubDataIDs | 0x005BD410 | 0x1BD410 | thiscall | void GetSubDataIDs(QualifiedDataIDArray* id_array) |
| GetTargetTypeFromComponentID (static) | 0x005BD070 | 0x1BD070 | cdecl | unsigned int GetTargetTypeFromComponentID(const unsigned int scid) |
| InqSpellComponentBase | 0x0048A1F0 | 0x08A1F0 | thiscall | int InqSpellComponentBase(const unsigned int key, SpellComponentBase* sbase) |
| SCIDtoWCID (static) | 0x005BD3C0 | 0x1BD3C0 | cdecl | IDClass* SCIDtoWCID(IDClass* result, const unsigned int scid) |
| SchoolOfMagic2WCID (static) | 0x005BD2C0 | 0x1BD2C0 | cdecl | IDClass* SchoolOfMagic2WCID(IDClass* result, unsigned int scid) |
| WCIDtoSCID (static) | 0x005BD310 | 0x1BD310 | cdecl | unsigned int WCIDtoSCID(IDClass wcid) |

---

## struct SpellComponentBase

DAT-loaded definition of one spell reagent type.

| # | field | C# type | C++ type | notes |
|---|---|---|---|---|
| 0 | a0 | PackObj | PackObj | base |
| 1 | _name | PStringBase\<char\> | PStringBase\<char\> | |
| 2 | _category | SpellComponentCategory | SpellComponentCategory | enum |
| 3 | _iconID | UInt32 | unsigned int | DAT icon id |
| 4 | _type | SpellComponentType | SpellComponentType | enum |
| 5 | _gesture | UInt32 | unsigned int | animation gesture id |
| 6 | _time | Single | float | cast time contribution |
| 7 | _text | PStringBase\<char\> | PStringBase\<char\> | spoken text |
| 8 | _CDM | Single | float | component destruction modifier |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

### SpellComponentBase functions

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| __Ctor (copy) | 0x005BD360 | 0x1BD360 | thiscall | void SpellComponentBase(SpellComponentBase* __that) |
| Init | 0x005BCF60 | 0x1BCF60 | thiscall | void Init() |
| InqName | 0x00597D40 | 0x197D40 | thiscall | PStringBase\<char\>* InqName(PStringBase\<char\>* result) |
| Pack | 0x005BCEB0 | 0x1BCEB0 | thiscall | unsigned int Pack(void** addr, unsigned int size) |
| UnPack | 0x005BCFA0 | 0x1BCFA0 | thiscall | int UnPack(void** addr, unsigned int size) |

---

## struct ClientCombatSystem

| # | field | C# type | C++ type | notes |
|---|---|---|---|---|
| 0 | a0 | ClientSystem | ClientSystem | base |
| 1 | a1 | IInputActionCallback | IInputActionCallback | base |
| 2 | a2 | QualityChangeHandler | QualityChangeHandler | base |
| 3 | m_cTurbineRefCount | Turbine_RefCount | Turbine_RefCount | |
| 4 | jump_pending | Byte | bool | |
| 5 | m_bTrackingTarget | Byte | bool | |
| 6 | combatMode | COMBAT_MODE | COMBAT_MODE | current mode |
| 7 | pendingCombatMode | COMBAT_MODE | COMBAT_MODE | queued mode change |
| 8 | requestedAttackHeight | ATTACK_HEIGHT | ATTACK_HEIGHT | |
| 9 | buildStartTime | Double | long double | |
| 10 | buildInProgress | Byte | bool | |
| 11 | powerBarMode | PowerBarMode | PowerBarMode | |
| 12 | latestPowerBarLevel | Single | float | 0.0-1.0 |
| 13 | attackInProgress | Byte | bool | |
| 14 | attackServerResponsePending | Byte | bool | |
| 15 | attackRequestInProgress | Byte | bool | |
| 16 | requestedAttackPower | Single | float | |
| 17 | repeatAttacking | Byte | bool | |
| 18 | currentBuildIsAutomatic | Byte | bool | |
| 19 | targetWillinglyLost | Byte | bool | |
| 20 | attackWhenResponseReceived | Byte | bool | |
| 21 | attackWhenResponseReceived_Power | Single | float | |
| 22 | m_rUIRequestedPower | Single | float | UI-requested power level |
| 23 | m_bAdvancedCombatMode | Byte | bool | |
| 24 | lastAttackedTime | Double | long double | |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

### ClientCombatSystem functions

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| Begin | 0x0056B1A0 | 0x16B1A0 | thiscall | void Begin() |
| HandleMagicAction | 0x0056B420 | 0x16B420 | thiscall | bool HandleMagicAction(InputEvent* i_evt) |
| SetPowerBarLevel | 0x0056B5D0 | 0x16B5D0 | thiscall | void SetPowerBarLevel(float level) |
| StartAttackRequest | 0x0056CD90 | 0x16CD90 | thiscall | void StartAttackRequest() |
| UseTime | 0x0056CF40 | 0x16CF40 | thiscall | void UseTime() |
| ToggleCombatMode | 0x0056D610 | 0x16D610 | thiscall | void ToggleCombatMode() |
| OnShutdown | 0x0056B250 | 0x16B250 | thiscall | void OnShutdown() |
| QueryInterface | 0x0056B990 | 0x16B990 | thiscall | TResult* QueryInterface(TResult* result, Turbine_GUID* i_rcInterface, void** o_ppvInterface) |
| GetPowerBarLevel | 0x0056BB20 | 0x16BB20 | thiscall | float GetPowerBarLevel() |
| AbortAutomaticAttack | 0x0056BBD0 | 0x16BBD0 | thiscall | void AbortAutomaticAttack() |
| HandleAttackerNotificationEvent | 0x0056C160 | 0x16C160 | thiscall | void HandleAttackerNotificationEvent(PStringBase\<char\>* defenders_name, DAMAGE_TYPE dtype, long double php, int hp, int critical, __int64 attack_conditions) |
| SetCombatMode | 0x0056CB80 | 0x16CB80 | thiscall | void SetCombatMode(COMBAT_MODE i_NewCombatMode, bool i_bPlayerRequested) |
| GetDefaultCombatMode | 0x0056C050 | 0x16C050 | thiscall | COMBAT_MODE GetDefaultCombatMode(bool _quiet) |
| Handle_Combat__QueryHealthResponse | 0x0056B2A0 | 0x16B2A0 | thiscall | unsigned int Handle_Combat__QueryHealthResponse(unsigned int target, float health) |
| FinishJump | 0x0056B6F0 | 0x16B6F0 | thiscall | void FinishJump() |
| Release | 0x0056B960 | 0x16B960 | thiscall | unsigned int Release() |
| HandleCommenceAttackEvent | 0x0056BA60 | 0x16BA60 | thiscall | void HandleCommenceAttackEvent() |
| OnBeginCharacterSession | 0x0056BC30 | 0x16BC30 | thiscall | void OnBeginCharacterSession() |
| CommenceJump | 0x0056BCD0 | 0x16BCD0 | thiscall | void CommenceJump() |
| GetAttackTarget | 0x0056B630 | 0x16B630 | thiscall | unsigned int GetAttackTarget() |
| PlayerInReadyPosition | 0x0056C570 | 0x16C570 | thiscall | bool PlayerInReadyPosition(bool _considerAttackingReady) |
| RecvNotice_SelectionChanged | 0x0056CAD0 | 0x16CAD0 | thiscall | void RecvNotice_SelectionChanged() |
| HandleAttackDoneEvent | 0x0056D250 | 0x16D250 | thiscall | void HandleAttackDoneEvent(const unsigned int etype) |
| SetRequestedAttackHeight | 0x0056D640 | 0x16D640 | thiscall | void SetRequestedAttackHeight(ATTACK_HEIGHT _height) |
| HandleCombatAction | 0x0056E3B0 | 0x16E3B0 | thiscall | bool HandleCombatAction(InputEvent* i_evt) |
| ObjectIsAttackable | 0x0056B340 | 0x16B340 | thiscall | bool ObjectIsAttackable(unsigned int _objectID) |
| RepeatAttackInProgress | 0x0056B5A0 | 0x16B5A0 | thiscall | bool RepeatAttackInProgress() |
| UpdateTargetTracking | 0x0056B690 | 0x16B690 | thiscall | void UpdateTargetTracking() |
| OnEndCharacterSession | 0x0056BC70 | 0x16BC70 | thiscall | void OnEndCharacterSession() |
| ExecuteAttack | 0x0056C8C0 | 0x16C8C0 | thiscall | void ExecuteAttack(ATTACK_HEIGHT _attackHeight, bool _expectServerResponse) |
| HandleEvasionAttackerNotificationEvent | 0x0056D4F0 | 0x16D4F0 | thiscall | void HandleEvasionAttackerNotificationEvent(PStringBase\<char\>* defenders_name) |
| OnAction | 0x0056E640 | 0x16E640 | thiscall | bool OnAction(InputEvent* i_evt) |
| EndAttackRequest | 0x0056CE30 | 0x16CE30 | thiscall | void EndAttackRequest(ATTACK_HEIGHT _attackHeight, float _power) |
| HandleVictimNotificationEvent | 0x0056D160 | 0x16D160 | thiscall | int HandleVictimNotificationEvent(void* buff, unsigned int size) |
| HandleEvasionDefenderNotificationEvent | 0x0056D370 | 0x16D370 | thiscall | void HandleEvasionDefenderNotificationEvent(PStringBase\<char\>* attackers_name) |
| HandleDefenderNotificationEvent | 0x0056D670 | 0x16D670 | thiscall | void HandleDefenderNotificationEvent(PStringBase\<char\>* attackers_name, DAMAGE_TYPE dtype, long double php, int hp, int part, int critical, __int64 attack_conditions) |
| AttemptStartBuildingAttack | 0x0056C850 | 0x16C850 | thiscall | void AttemptStartBuildingAttack() |
| AutoTarget | 0x0056C9D0 | 0x16C9D0 | thiscall | void AutoTarget() |
| GetCombatSystem (static) | 0x0056B210 | 0x16B210 | cdecl | ClientCombatSystem* GetCombatSystem() |
| OnStartup | 0x0056B220 | 0x16B220 | thiscall | void OnStartup() |
| CompatibleCombatMode | 0x0056B2C0 | 0x16B2C0 | thiscall | bool CompatibleCombatMode(COMBAT_MODE i_combatMode) |
| RegisterInputMaps | 0x0056B760 | 0x16B760 | thiscall | void RegisterInputMaps(COMBAT_MODE i_CurrentMode, COMBAT_MODE i_PreviousMode) |
| StartPowerBarBuild | 0x0056BAF0 | 0x16BAF0 | thiscall | void StartPowerBarBuild() |
| TrackTarget | 0x0056BC10 | 0x16BC10 | thiscall | void TrackTarget(bool i_bTrackTarget) |
| OnQualityChanged | 0x0056CF00 | 0x16CF00 | thiscall | void OnQualityChanged(CWeenieObject* cwobj, StatType stype, unsigned int senum) |
| HandlePlayerDeathEvent | 0x0056D070 | 0x16D070 | thiscall | int HandlePlayerDeathEvent(void* buff, unsigned int size) |
| HidePowerBar | 0x0056B5F0 | 0x16B5F0 | thiscall | void HidePowerBar() |
| GetJumpPowerLevel | 0x0056BD90 | 0x16BD90 | thiscall | float GetJumpPowerLevel() |
| __Ctor | 0x0056BDD0 | 0x16BDD0 | thiscall | void ClientCombatSystem() |
| DoJump | 0x0056BE50 | 0x16BE50 | thiscall | void DoJump(bool autonomous) |

---

## Enums

### SpellType (UInt32)

```
Undef_SpellType              = 0x0
Enchantment_SpellType        = 0x1
Projectile_SpellType         = 0x2
Boost_SpellType              = 0x3
Transfer_SpellType           = 0x4
PortalLink_SpellType         = 0x5
PortalRecall_SpellType       = 0x6
PortalSummon_SpellType       = 0x7
PortalSending_SpellType      = 0x8
Dispel_SpellType             = 0x9
LifeProjectile_SpellType     = 0xA
FellowBoost_SpellType        = 0xB
FellowEnchantment_SpellType  = 0xC
FellowPortalSending_SpellType= 0xD
FellowDispel_SpellType       = 0xE
EnchantmentProjectile_SpellType= 0xF
FORCE_SpellType_32_BIT       = 0x7FFFFFFF
```

### COMBAT_MODE (UInt32) -- two conflicting definitions in source (use enum.cs as authoritative)

```
UNDEF_COMBAT_MODE     = 0x0
NONCOMBAT_COMBAT_MODE = 0x1
MELEE_COMBAT_MODE     = 0x2
MISSILE_COMBAT_MODE   = 0x4
MAGIC_COMBAT_MODE     = 0x8
VALID_COMBAT_MODES    = 0xF   (mask)
COMBAT_COMBAT_MODE    = 0xE   (melee|missile|magic)
FORCE_COMBAT_MODE_32_BIT = 0x7FFFFFFF
```

### ATTACK_HEIGHT (UInt32)

```
UNDEF_ATTACK_HEIGHT  = 0x0
HIGH_ATTACK_HEIGHT   = 0x1
MEDIUM_ATTACK_HEIGHT = 0x2
LOW_ATTACK_HEIGHT    = 0x3
```

### PowerBarMode

```
PBM_UNDEF           = 0x0
PBM_COMBAT          = 0x1
PBM_ADVANCED_COMBAT = 0x2
PBM_JUMP            = 0x3
PBM_DDD             = 0x4
```

### DAMAGE_TYPE (UInt32)

```
UNDEF_DAMAGE_TYPE    = 0x0
SLASH_DAMAGE_TYPE    = 0x1
PIERCE_DAMAGE_TYPE   = 0x2
BLUDGEON_DAMAGE_TYPE = 0x4
COLD_DAMAGE_TYPE     = 0x8
FIRE_DAMAGE_TYPE     = 0x10
ACID_DAMAGE_TYPE     = 0x20
ELECTRIC_DAMAGE_TYPE = 0x40
HEALTH_DAMAGE_TYPE   = 0x80
STAMINA_DAMAGE_TYPE  = 0x100
MANA_DAMAGE_TYPE     = 0x200
NETHER_DAMAGE_TYPE   = 0x400
BASE_DAMAGE_TYPE     = 0x10000000
FORCE_DAMAGE_TYPE_32_BIT = 0x7FFFFFFF
```

### SpellComponentCategory (UInt32)

```
Scarab_SpellComponentCategory             = 0x0
Herb_SpellComponentCategory               = 0x1
PowderedGem_SpellComponentCategory        = 0x2
AlchemicalSubstance_SpellComponentCategory= 0x3
Talisman_SpellComponentCategory           = 0x4
Taper_SpellComponentCategory              = 0x5
Pea_SpellComponentCategory                = 0x6
Num_SpellComponentCategories              = 0x7
Undef_SpellComponentCategory              = 0x8
FORCE_SpellComponentCategory_32_BIT       = 0x7FFFFFFF
```

### SpellComponentType (UInt32)

```
Undef_SpellComponentType         = 0x0
Power_SpellComponentType         = 0x1
Action_SpellComponentType        = 0x2
ConceptPrefix_SpellComponentType = 0x3
ConceptSuffix_SpellComponentType = 0x4
Target_SpellComponentType        = 0x5
Accent_SpellComponentType        = 0x6
Pea_SpellComponentType           = 0x7
FORCE_SpellComponentType_32_BIT  = 0x7FFFFFFF
```

### SpellIndex (UInt32) -- bitfield used in CSpellBase._bitfield

```
Undef_SpellIndex       = 0x0
Resistable_SpellIndex  = 0x1
PKSensitive_SpellIndex = 0x2
Beneficial_SpellIndex  = 0x4
SelfTargeted_SpellIndex= 0x8
Reversed_SpellIndex    = 0x10
NotIndoor_SpellIndex   = 0x20
NotOutdoor_SpellIndex  = 0x40
```

---

## Notes / gotchas

- **QueryInterface VA suspect**: The source line for `ClientMagicSystem::QueryInterface` reads `0x0057D00` -- only 7 hex digits. Likely a typo for `0x00567D00` (RVA 0x167D00), which fits the surrounding address range. Treat as unverified until confirmed.
- **COMBAT_MODE duplicate**: Defined in both `_Enums.cs` (short names: UNDEF/NONCOMBAT/MELEE/MISSILE/MAGIC/COMBAT) and `enum.cs` (longer names with `_COMBAT_MODE` suffix, adds VALID_COMBAT_MODES=0xF). The values agree; enum.cs is more complete.
- **gmSpellcastingUI.m_subMenus**: Declared as `int` in the C# binding but the commented-out fields indicate 7 SpellCastSubMenu embedded structs. Real struct is significantly larger than the C# binding suggests; do not use field offsets past `m_endowmentSpellID` without RE confirmation.
- **CastSpell (static cdecl)** at RVA 0x168DE0 is the single call site for casting a spell by ID -- directly callable for Phase 6 input write-back without needing to go through the UI.
- **FreeHandsAndCastSpell** at RVA 0x167C90 handles the "drop weapon, then cast" flow -- useful for magic combat mode injection.
- **GetMagicSystem / GetCombatSystem**: These are static cdecl factories that return the singleton pointer without dereferencing the global directly; prefer these over reading s_pMagicSystem / s_pCombatSystem raw if calling from injected code.
- **CEnchantmentRegistry unverified functions** (0xDEADBEEF VAs, candidates from comments): AddEnchantmentToList (.text:00593DF0), AttemptToReplaceSpellInList (.text:00593D00), CountSpellsInList (.text:00593CD0), CullEnchantmentsFromList (.text:00594470), Duel (.text:005942B0), EnchantAttribute2nd (.text:00594670), EnchantAttribute (.text:00594570), GetEnchantmentsInEffectFromList (.text:00594430), OnCooldown (.text:005943C0), RemoveEnchantment (.text:005944E0), RemoveEnchantmentFromList (.text:00594360), UpdateEnchantment (.text:00593E70), UpdateSpellTotals (.text:00593C40).
