# CharGen -- Character Generation / Character-Select Structs & Functions

Covers all structs, functions, and enums for AC character generation and the character-select UI.

Source: `Chorizite.NativeClientBootstrapper/AcClient/CharGen.cs`, `Chorizite.NativeClientBootstrapper/AcClient/enum.cs`, `Chorizite.NativeClientBootstrapper/AcClient/_Enums.cs`

---

## Enums

### CG_VERIFICATION_RESPONSE (UInt32)
```
UNDEF_CG_VERIFICATION_RESPONSE        = 0x0
CG_VERIFICATION_RESPONSE_OK           = 0x1
CG_VERIFICATION_RESPONSE_PENDING      = 0x2
CG_VERIFICATION_RESPONSE_NAME_IN_USE  = 0x3
CG_VERIFICATION_RESPONSE_NAME_BANNED  = 0x4
CG_VERIFICATION_RESPONSE_CORRUPT      = 0x5
CG_VERIFICATION_RESPONSE_DATABASE_DOWN = 0x6
CG_VERIFICATION_RESPONSE_ADMIN_PRIVILEGE_DENIED = 0x7
NUM_CG_VERIFICATION_RESPONSES         = 0x8
FORCE_CG_VERIFICATION_RESPONSE_32_BIT = 0x7FFFFFFF
```

### EnterChargen (UInt32)
```
ENTER_NEW             = 0x0
ENTER_CONTINUE        = 0x1
ENTER_RANDOM          = 0x2
FORCE_EnterChargen_32_BIT = 0x7FFFFFFF
```

### Method_CG (UInt32)
Empty enum (no declared members).

### AdvancedMethod_CG (UInt32)
Empty enum (no declared members).

### gmCharGenMainUI::ECGProgress (UInt32)
```
ECG_INVALID    = 0x0
ECG_HERTAGE    = 0x1
ECG_PROFESSION = 0x2
ECG_SKILLS     = 0x3
ECG_APPEARANCE = 0x4
ECG_TOWN       = 0x5
ECG_SUMMARY    = 0x6
```

### gmCGProfessionPage::EProfession (UInt32)
```
ECG_CUSTOM      = 0x0
ECG_BOWHUNTER   = 0x1
ECG_SWASHBUCKLER = 0x2
ECG_LIFECASTER  = 0x3
ECG_WARMAGE     = 0x4
ECG_WAYFARER    = 0x5
ECG_SOLDIER     = 0x6
```

### gmCGAppearancePage::EParts (UInt32)
```
ECG_PARTS_INVALID   = 0x0
ECG_PARTS_HAIR      = 0x1
ECG_PARTS_EYES      = 0x2
ECG_PARTS_NOSE      = 0x3
ECG_PARTS_MOUTH     = 0x4
ECG_PARTS_SKIN      = 0x5
ECG_PARTS_HEADGEAR  = 0x6
ECG_PARTS_SHIRT     = 0x7
ECG_PARTS_TROUSERS  = 0x8
ECG_PARTS_FOOTWEAR  = 0x9
```

### gmCGAppearancePage::ERotateDirection (UInt32)
```
ECG_ROTATE_INVALID           = 0x0
ECG_ROTATE_CLOCKWISE         = 0x1
ECG_ROTATE_COUNTERCLOCKWISE  = 0x2
```

### gmCGAppearancePage::EGender (UInt32)
```
ECG_GENDER_INVALID = 0x0
ECG_GENDER_FEMALE  = 0x1
ECG_GENDER_MALE    = 0x2
```

### gmCGAppearancePage::EType (UInt32)
```
ECG_CHOICE_INVALID = 0x0
ECG_CHOICE_FACE    = 0x1
ECG_CHOICE_CLOTHES = 0x2
```

### gmCGTownPage::ETown (UInt32)
```
ECG_TOWN_INVALID  = 0x0
ECG_TOWN_HOLTBURG = 0x1
ECG_TOWN_SHOUSHI  = 0x2
ECG_TOWN_YARAQ    = 0x3
ECG_TOWN_SANAMAR  = 0x4
```

---

## Struct: ClientCharGenState

Wraps `CharGenState` with palette data for the face display.

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | CharGenState | CharGenState | CharGenState | embedded base |
| 1 | grayFacePal | Palette* | Palette* | |
| 2 | trueFacePal | Palette* | Palette* | |
| 3 | trueFacePalChangeNum | Int32 | int | |

### ClientCharGenState -- Functions

| function | VA | RVA | conv | C++ signature |
|----------|----|-----|------|---------------|
| __Ctor | 0x00564660 | 0x164660 | thiscall | `void ClientCharGenState::ClientCharGenState(ClientCharGenState*)` |
| __Dtor | 0x00564700 | 0x164700 | thiscall | `void ClientCharGenState::~ClientCharGenState(ClientCharGenState*)` |
| GetColorFromPal | 0x00564730 | 0x164730 | thiscall | `UInt32 ClientCharGenState::GetColorFromPal(ClientCharGenState*, IDClass<_tagDataID,32,0> _palID, Int32 _colorNum)` |
| UpdateTrueFacePal | 0x005647C0 | 0x1647C0 | thiscall | `void ClientCharGenState::UpdateTrueFacePal(ClientCharGenState*)` |

---

## Struct: CharGenState

Core character-generation state machine. Contains all appearance, attribute, skill, and character creation state.

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | vfptr | Vtbl* | CharGenStateVtbl* | vtable pointer |
| 1 | CharGenResult | ACCharGenResult | ACCharGenResult | embedded |
| 2 | beginRequest | Int32 | int | |
| 3 | heritageGroupFrozen | Int32 | int | |
| 4 | sexFrozen | Int32 | int | |
| 5 | appearanceFrozen | Int32 | int | |
| 6 | clothingFrozen | Int32 | int | |
| 7 | mHeritageGroup | UInt32 | unsigned int | |
| 8 | mGender | UInt32 | unsigned int | |
| 9 | eyesStrip | Int32 | int | |
| 10 | noseStrip | Int32 | int | |
| 11 | mouthStrip | Int32 | int | |
| 12 | hairColor | Int32 | int | |
| 13 | eyeColor | Int32 | int | |
| 14 | hairStyle | Int32 | int | |
| 15 | headgearStyle | Int32 | int | |
| 16 | headgearColor | Int32 | int | |
| 17 | shirtStyle | Int32 | int | |
| 18 | shirtColor | Int32 | int | |
| 19 | trousersStyle | Int32 | int | |
| 20 | trousersColor | Int32 | int | |
| 21 | footwearStyle | Int32 | int | |
| 22 | footwearColor | Int32 | int | |
| 23 | numHeadgearColors | Int32 | int | |
| 24 | numShirtColors | Int32 | int | |
| 25 | numTrousersColors | Int32 | int | |
| 26 | numFootwearColors | Int32 | int | |
| 27 | headgearPaletteTemplateIDs | UInt32* | UInt32* | |
| 28 | shirtPaletteTemplateIDs | UInt32* | UInt32* | |
| 29 | trousersPaletteTemplateIDs | UInt32* | UInt32* | |
| 30 | footwearPaletteTemplateIDs | UInt32* | UInt32* | |
| 31 | headgearPalSetIDs | UInt32* | UInt32* | |
| 32 | shirtPalSetIDs | UInt32* | UInt32* | |
| 33 | trousersPalSetIDs | UInt32* | UInt32* | |
| 34 | footwearPalSetIDs | UInt32* | UInt32* | |
| 35 | skinShade | Double | long double | 8 bytes |
| 36 | hairShade | Double | long double | 8 bytes |
| 37 | headgearShade | Double | long double | 8 bytes |
| 38 | shirtShade | Double | long double | 8 bytes |
| 39 | trousersShade | Double | long double | 8 bytes |
| 40 | footwearShade | Double | long double | 8 bytes |
| 41 | method | Method_CG | Method_CG | enum, 4 bytes |
| 42 | advancedMethod | AdvancedMethod_CG | AdvancedMethod_CG | enum, 4 bytes |
| 43 | template_ | Int32 | int | trailing _ avoids keyword |
| 44 | strength | Int32 | int | |
| 45 | endurance | Int32 | int | |
| 46 | coordination | Int32 | int | |
| 47 | quickness | Int32 | int | |
| 48 | focus | Int32 | int | |
| 49 | self | Int32 | int | |
| 50 | totalAtrbCredits | Int32 | int | |
| 51 | remainingAtrbCredits | Int32 | int | |
| 52 | atrbMin | Int32 | int | |
| 53 | atrbMax | Int32 | int | |
| 54 | totalNumSkills | Int32 | int | |
| 55 | skillLevels | SKILL_ADVANCEMENT_CLASS* | SKILL_ADVANCEMENT_CLASS* | |
| 56 | totalSkillCredits | Int32 | int | |
| 57 | remainingSkillCredits | Int32 | int | |
| 58 | spellKnown | Int32* | Int32* | |
| 59 | skillRecordList | _List<PTR<SkillRecord>> | List<SkillRecord*> | |
| 60 | name | fixed Char[33] | char[33] | character name buffer |
| 61 | linkingWord | Int32 | int | |
| 62 | startArea | Int32 | int | |
| 63 | setupID | UInt32 | unsigned int | model setup ID |
| 64 | animID | UInt32 | unsigned int | |
| 65 | setupChanged | Int32 | int | |
| 66 | slot | Int32 | int | character slot index |
| 67 | password | fixed Char[20] | char[20] | |
| 68 | verificationState | CG_VERIFICATION_RESPONSE | CG_VERIFICATION_RESPONSE | |
| 69 | createAsAdmin | Int32 | int | |
| 70 | createAsEnvoy | Int32 | int | |
| 71 | bAttribLocked | fixed Int32[7] | int[7] | one per attribute |
| 72 | skillTable | SkillTable* | SkillTable* | |
| 73 | attribute2ndTable | Attribute2ndTable* | Attribute2ndTable* | |
| 74 | enterChargen | EnterChargen | EnterChargen | entry mode enum |
| 75 | CharGenData | ACCharGenData* | ACCharGenData* | |

### CharGenState::Vtbl

| # | function pointer | C++ signature |
|---|------------------|---------------|
| 0 | UpdateTrueFacePal | `void (thiscall*)(CharGenState*)` |
| 1 | GetRandomReal | `long double (thiscall*)(CharGenState*)` |

### CharGenState -- Functions

Verified addresses (non-DEADBEEF only):

| function | VA | RVA | conv | C++ signature |
|----------|----|-----|------|---------------|
| GetBaldState | 0x005C6280 | 0x1C6280 | thiscall | `Int32 CharGenState::GetBaldState(CharGenState*)` |
| RandomizeCharacter | 0x005C7D60 | 0x1C7D60 | thiscall | `void CharGenState::RandomizeCharacter(CharGenState*, bool hasThroneOfDestiny)` |
| GetRandomReal | 0x005646E0 | 0x1646E0 | thiscall | `long double CharGenState::GetRandomReal(CharGenState*)` |
| SetSkinShade | 0x005C4830 | 0x1C4830 | thiscall | `long double CharGenState::SetSkinShade(CharGenState*, long double _skinShade)` |
| GetAttribute | 0x005C4990 | 0x1C4990 | thiscall | `Int32 CharGenState::GetAttribute(CharGenState*, UInt32 _attr)` |
| ResetSkillLevels | 0x005C5390 | 0x1C5390 | thiscall | `void CharGenState::ResetSkillLevels(CharGenState*)` |
| GetFootwearPaletteTemplateID | 0x005C4960 | 0x1C4960 | thiscall | `UInt32 CharGenState::GetFootwearPaletteTemplateID(CharGenState*, Int32 _num)` |
| SetSlot | 0x005C4D40 | 0x1C4D40 | thiscall | `void CharGenState::SetSlot(CharGenState*, Int32 _slot)` |
| SetHairColor | 0x005C4890 | 0x1C4890 | thiscall | `Int32 CharGenState::SetHairColor(CharGenState*, Int32 _hairColor)` |
| SetVerificationState | 0x005C4780 | 0x1C4780 | thiscall | `void CharGenState::SetVerificationState(CharGenState*, CG_VERIFICATION_RESPONSE)` |
| GetVerificationState | 0x005C4790 | 0x1C4790 | thiscall | `CG_VERIFICATION_RESPONSE CharGenState::GetVerificationState(CharGenState*)` |
| GetTrousersPaletteTemplateID | 0x005C4930 | 0x1C4930 | thiscall | `UInt32 CharGenState::GetTrousersPaletteTemplateID(CharGenState*, Int32 _num)` |
| GetSetupID | 0x005C6A70 | 0x1C6A70 | thiscall | `IDClass<_tagDataID,32,0>* CharGenState::GetSetupID(CharGenState*, IDClass<_tagDataID,32,0>* result)` |
| UpdateRemainingSkillCredits | 0x005C47A0 | 0x1C47A0 | thiscall | `void CharGenState::UpdateRemainingSkillCredits(CharGenState*)` |
| SetHairShade | 0x005C4860 | 0x1C4860 | thiscall | `long double CharGenState::SetHairShade(CharGenState*, long double _hairShade)` |
| GetSkillScore | 0x005C5B30 | 0x1C5B30 | thiscall | `Int32 CharGenState::GetSkillScore(CharGenState*, UInt32 skill)` |
| GetShirtPaletteTemplateID | 0x005C4900 | 0x1C4900 | thiscall | `UInt32 CharGenState::GetShirtPaletteTemplateID(CharGenState*, Int32 _num)` |
| GetRandomInt (2-arg) | 0x005646C0 | 0x1646C0 | thiscall | `Int32 CharGenState::GetRandomInt(CharGenState*, Int32 range, Int32 exclude)` |
| GetRandomInt (1-arg) | 0x005646B0 | 0x1646B0 | thiscall | `Int32 CharGenState::GetRandomInt(CharGenState*, Int32 range)` |
| SetEyeColor | 0x005C48B0 | 0x1C48B0 | thiscall | `Int32 CharGenState::SetEyeColor(CharGenState*, Int32 _eyeColor)` |
| GetHeadgearPaletteTemplateID | 0x005C48D0 | 0x1C48D0 | thiscall | `UInt32 CharGenState::GetHeadgearPaletteTemplateID(CharGenState*, Int32 _num)` |
| GetAbsRemainingCredits | 0x005C4B00 | 0x1C4B00 | thiscall | `Int32 CharGenState::GetAbsRemainingCredits(CharGenState*, UInt32 _curAtrb)` |
| ApplyDefaultTemplate | 0x005C5970 | 0x1C5970 | thiscall | `void CharGenState::ApplyDefaultTemplate(CharGenState*)` |
| __Dtor | 0x005C5DB0 | 0x1C5DB0 | thiscall | `void CharGenState::~CharGenState(CharGenState*)` |

Unverified (DEADBEEF) functions with candidate .text addresses (DO NOT use for hooking without RE verification):

| function | candidates (unverified) | C++ signature |
|----------|------------------------|---------------|
| SetCoordination | .text:005C4760 | `Int32 __thiscall(CharGenState*, Int32, Int32)` |
| RandomizeFootwear | .text:005C6070 | `void __thiscall(CharGenState*)` |
| SetHeritageGroup | .text:005C67A0 | `void __thiscall(CharGenState*, UInt32)` |
| SetSkillLevel | .text:005C3C20 | `Int32 __thiscall(CharGenState*, UInt32, SKILL_ADVANCEMENT_CLASS)` |
| ApplyTemplate | .text:005C5080 | `void __thiscall(CharGenState*)` |
| Reset | .text:005C68A0 | `void __thiscall(CharGenState*)` |
| GetAttributeName | .text:005C3A20 | `void __thiscall(CharGenState*, UInt32, Char*)` |
| SetName | .text:005C3D10 | `void __thiscall(CharGenState*, const Char*)` |
| SetQuickness | .text:005C47E0 | `Int32 __thiscall(CharGenState*, Int32, Int32)` |
| SetFootwearStyle | .text:005C56C0 | `Int32 __thiscall(CharGenState*, Int32)` |
| SetTemplate | .text:005C5A60 | `Int32 __thiscall(CharGenState*, Int32, Int32)` |
| RandomizeTemplate | .text:005C6500 | `void __thiscall(CharGenState*)` |
| RandomizeClothing | .text:005C6770 | `void __thiscall(CharGenState*, Int32)` |
| ResetSkillLevels | .text:005C43B0 | `void __thiscall(CharGenState*)` |
| FitTemplateToCharacter | .text:005C6130 | `void __thiscall(CharGenState*)` |
| BalanceAttributes | .text:005C3DF0 | `void __thiscall(CharGenState*, UInt32)` |
| SetHeadgearStyle | .text:005C5350 | `Int32 __thiscall(CharGenState*, Int32)` |
| RandomizeStartArea | .text:005C59E0 | `void __thiscall(CharGenState*)` |
| ResetAttributeLock | .text:005C3BC0 | `void __thiscall(CharGenState*)` |
| RandomizeShirt | .text:005C5EF0 | `void __thiscall(CharGenState*)` |
| ConstrainAllByGender | .text:005C5B80 | `void __thiscall(CharGenState*)` |
| ConstrainAllByHeritage | .text:005C6590 | `void __thiscall(CharGenState*)` |
| __Ctor | .text:005C6A50 | `void __thiscall(CharGenState*)` |
| GetCharGenResult | .text:005C4030 | `ACCharGenResult* __thiscall(CharGenState*)` |
| SetSelf | .text:005C48E0 | `Int32 __thiscall(CharGenState*, Int32, Int32)` |
| SetFocus | .text:005C4860 | `Int32 __thiscall(CharGenState*, Int32, Int32)` |
| SetEndurance | .text:005C46E0 | `Int32 __thiscall(CharGenState*, Int32, Int32)` |
| SetStrength | .text:005C4660 | `Int32 __thiscall(CharGenState*, Int32, Int32)` |
| RandomizeAppearance | .text:005C4F10 | `void __thiscall(CharGenState*, Int32)` |
| RandomizeSkills | .text:005C57E0 | `void __thiscall(CharGenState*)` |
| RandomizeHeadgear | .text:005C5E10 | `void __thiscall(CharGenState*, Int32)` |
| RandomizeTrousers | .text:005C5FB0 | `void __thiscall(CharGenState*)` |
| SetGender | .text:005C64A0 | `void __thiscall(CharGenState*, UInt32)` |
| LockAttribute | .text:005C3BE0 | `void __thiscall(CharGenState*, UInt32, Int32)` |
| SetShirtStyle | .text:005C5480 | `Int32 __thiscall(CharGenState*, Int32)` |
| SetTrousersStyle | .text:005C55A0 | `Int32 __thiscall(CharGenState*, Int32)` |
| StoreColorInformation | .text:005C44D0 | `void __thiscall(CharGenState*, IDClass, Int32*, UInt32**, IDClass**, Sex_CG*)` |
| SetStartArea | .text:005C4000 | `void __thiscall(CharGenState*, Int32)` |
| GetSkillLevel | .text:005C3C00 | `SKILL_ADVANCEMENT_CLASS __thiscall(CharGenState*, UInt32)` |
| RandomizeHeritageGroup | .text:005C6A20 | `void __thiscall(CharGenState*, bool)` |
| GetTrousersPalSetID | .text:005C3DB0 | `IDClass* __thiscall(CharGenState*, IDClass*, Int32)` |
| GetFootwearPalSetID | .text:005C3DD0 | `IDClass* __thiscall(CharGenState*, IDClass*, Int32)` |
| GetHeadgearPalSetID | .text:005C3D70 | `IDClass* __thiscall(CharGenState*, IDClass*, Int32)` |
| GetShirtPalSetID | .text:005C3D90 | `IDClass* __thiscall(CharGenState*, IDClass*, Int32)` |

---

## Struct: ACCharGenData

Extends `CharGenData` (which extends `DBObj`) with per-start-area and per-heritage-group arrays. This is the character generation data object loaded from DAT.

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | CharGenData | CharGenData | CharGenData | embedded base (contains DBObj) |
| 1 | mStartAreaList | SmartArray<ACCharGenStartArea> | SmartArray<ACCharGenStartArea,1> | |
| 2 | mHeritageGroupList | HashTable<UInt32, HeritageGroup_CG> | HashTable<UInt32,HeritageGroup_CG,0> | keyed by heritage group ID |

### ACCharGenData -- Functions

| function | VA | RVA | conv | C++ signature |
|----------|----|-----|------|---------------|
| __scaDelDtor | 0x005C4760 | 0x1C4760 | thiscall | `void* ACCharGenData::'scalar deleting destructor'(ACCharGenData*, UInt32)` |
| FormatName | 0x005BE6A0 | 0x1BE6A0 | cdecl | `void ACCharGenData::FormatName(Char* _name)` -- static |
| GetHG | 0x005C3380 | 0x1C3380 | thiscall | `HeritageGroup_CG* ACCharGenData::GetHG(ACCharGenData*, HeritageGroup_CG* result, UInt32 heritage)` |
| GetSkillTrainedCost | 0x005C36B0 | 0x1C36B0 | thiscall | `Int32 ACCharGenData::GetSkillTrainedCost(ACCharGenData*, Int32 _skillID, UInt32 heritage, UInt32 gender)` |
| Serialize | 0x005C46B0 | 0x1C46B0 | thiscall | `void ACCharGenData::Serialize(ACCharGenData*, Archive* io_archive)` |
| GetSkillSpecializedCost | 0x005C37B0 | 0x1C37B0 | thiscall | `Int32 ACCharGenData::GetSkillSpecializedCost(ACCharGenData*, Int32 _skillID, UInt32 heritage, UInt32 gender)` |
| __Dtor | 0x005C4620 | 0x1C4620 | thiscall | `void ACCharGenData::~ACCharGenData(ACCharGenData*)` |
| __Ctor | 0x005C45E0 | 0x1C45E0 | thiscall | `void ACCharGenData::ACCharGenData(ACCharGenData*)` |

---

## Struct: CharGenData

Thin wrapper; base for ACCharGenData.

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | DBObj | DBObj | DBObj | embedded base |

### CharGenData -- Functions

| function | VA | RVA | conv | C++ signature |
|----------|----|-----|------|---------------|
| __vecDelDtor | 0x005BE4C0 | 0x1BE4C0 | thiscall | `void* CharGenData::'vector deleting destructor'(CharGenData*, UInt32)` |

---

## Struct: ACCharGenStartArea

One start area entry in `ACCharGenData.mStartAreaList`.

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | vfptr | Vtbl* | ACCharGenStartAreaVtbl* | vtable |
| 1 | name | PStringBase<Char> | PStringBase<Char> | |
| 2 | mPositionList | SmartArray<Position> | SmartArray<Position,1> | list of spawn positions |

### ACCharGenStartArea::Vtbl

| # | function pointer | C++ signature |
|---|------------------|---------------|
| 0 | Serialize | `void (thiscall*)(ACCharGenStartArea*, Archive*)` |

### ACCharGenStartArea -- Functions

| function | VA | RVA | conv | C++ signature |
|----------|----|-----|------|---------------|
| __vecDelDtor | 0x005BFC20 | 0x1BFC20 | thiscall | `void* ACCharGenStartArea::'vector deleting destructor'(ACCharGenStartArea*, UInt32)` |

---

## Struct: ACCharGenResult

The serializable result sent to the server to create a character.

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | CharGenResult | CharGenResult | CharGenResult | embedded base (contains PackObj) |
| 1 | heritageGroup | UInt32 | unsigned int | |
| 2 | gender | UInt32 | unsigned int | |
| 3 | eyesStrip | Int32 | int | |
| 4 | noseStrip | Int32 | int | |
| 5 | mouthStrip | Int32 | int | |
| 6 | hairColor | Int32 | int | |
| 7 | eyeColor | Int32 | int | |
| 8 | hairStyle | Int32 | int | |
| 9 | headgearStyle | Int32 | int | |
| 10 | shirtStyle | Int32 | int | |
| 11 | trousersStyle | Int32 | int | |
| 12 | footwearStyle | Int32 | int | |
| 13 | headgearColor | UInt32 | unsigned int | |
| 14 | shirtColor | UInt32 | unsigned int | |
| 15 | trousersColor | UInt32 | unsigned int | |
| 16 | footwearColor | UInt32 | unsigned int | |
| 17 | skinShade | Double | long double | 8 bytes |
| 18 | hairShade | Double | long double | 8 bytes |
| 19 | headgearShade | Double | long double | 8 bytes |
| 20 | shirtShade | Double | long double | 8 bytes |
| 21 | trousersShade | Double | long double | 8 bytes |
| 22 | footwearShade | Double | long double | 8 bytes |
| 23 | templateNum | Int32 | int | |
| 24 | strength | Int32 | int | |
| 25 | endurance | Int32 | int | |
| 26 | coordination | Int32 | int | |
| 27 | quickness | Int32 | int | |
| 28 | focus | Int32 | int | |
| 29 | self | Int32 | int | |
| 30 | numSkills | Int32 | int | |
| 31 | skillAdvancementClasses | SKILL_ADVANCEMENT_CLASS* | SKILL_ADVANCEMENT_CLASS* | |
| 32 | name | AC1Legacy.PStringBase<Char> | PStringBase<Char> | character name |
| 33 | slot | Int32 | int | character slot |
| 34 | classID | UInt32 | unsigned int | |
| 35 | startArea | UInt32 | unsigned int | |
| 36 | isAdmin | Int32 | int | |
| 37 | isEnvoy | Int32 | int | |

### ACCharGenResult -- Functions

| function | VA | RVA | conv | C++ signature |
|----------|----|-----|------|---------------|
| __Dtor | 0x005C8190 | 0x1C8190 | thiscall | `void ACCharGenResult::~ACCharGenResult(ACCharGenResult*)` |
| GetPackSize | 0x005C84C0 | 0x1C84C0 | thiscall | `UInt32 ACCharGenResult::GetPackSize(ACCharGenResult*)` |
| CG_UnPack | 0x005C85B0 | 0x1C85B0 | thiscall | `Int32 ACCharGenResult::CG_UnPack(ACCharGenResult*, void** buffer_vpr, Char* end)` |
| VerifyCharacterGenerationResult (instance) | 0x005C90C0 | 0x1C90C0 | thiscall | `Int32 ACCharGenResult::VerifyCharacterGenerationResult(ACCharGenResult*, const Int32 has_throne_of_destiny)` |
| SetName | 0x005C8140 | 0x1C8140 | thiscall | `void ACCharGenResult::SetName(ACCharGenResult*, AC1Legacy::PStringBase<Char>* newname)` |
| CG_Pack | 0x005C81E0 | 0x1C81E0 | thiscall | `void ACCharGenResult::CG_Pack(ACCharGenResult*, void** buffer_vpr, Char* end)` |
| VerifyCharacterGenerationResult (static) | 0x005C89D0 | 0x1C89D0 | cdecl | `Int32 ACCharGenResult::VerifyCharacterGenerationResult(ACCharGenResult* cgr, const Int32 has_throne_of_destiny)` |
| IsEnvoy | 0x005C8110 | 0x1C8110 | thiscall | `Int32 ACCharGenResult::IsEnvoy(ACCharGenResult*)` |
| GetClassID | 0x005C8130 | 0x1C8130 | thiscall | `IDClass<_tagDataID,32,0>* ACCharGenResult::GetClassID(ACCharGenResult*, IDClass<_tagDataID,32,0>* result)` |
| __vecDelDtor | 0x005C84F0 | 0x1C84F0 | thiscall | `void* ACCharGenResult::'vector deleting destructor'(ACCharGenResult*, UInt32)` |
| Pack | 0x005C8550 | 0x1C8550 | thiscall | `UInt32 ACCharGenResult::Pack(ACCharGenResult*, void** addr, UInt32 size)` |
| UnPack | 0x005C89B0 | 0x1C89B0 | thiscall | `Int32 ACCharGenResult::UnPack(ACCharGenResult*, void** addr, UInt32 size)` |

---

## Struct: CharGenResult

Base of ACCharGenResult; wraps PackObj.

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | PackObj | PackObj | PackObj | embedded base |

---

## Struct: HeritageGroup_CG

Per-heritage-group data record loaded from DAT. Keyed by heritage group ID.

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | vfptr | Vtbl* | HeritageGroup_CGVtbl* | vtable |
| 1 | name | PStringBase<Char> | PStringBase<Char> | |
| 2 | iconImage | UInt32 | unsigned int | DAT texture ID |
| 3 | setupID | UInt32 | unsigned int | model setup ID |
| 4 | environmentSetupID | UInt32 | unsigned int | |
| 5 | numAttributeCredits | Int32 | int | |
| 6 | numSkillCredits | Int32 | int | |
| 7 | mPrimaryStartAreaList | SmartArray<UInt32> | SmartArray<UInt32,1> | |
| 8 | mSecondaryStartAreaList | SmartArray<UInt32> | SmartArray<UInt32,1> | |
| 9 | mSkillList | SmartArray<Skill_CG> | SmartArray<Skill_CG,1> | |
| 10 | mTemplateList | SmartArray<Template_CG> | SmartArray<Template_CG,1> | |
| 11 | mGenderList | HashTable<UInt32, Sex_CG> | HashTable<UInt32,Sex_CG,0> | keyed by gender ID |

### HeritageGroup_CG::Vtbl

| # | function pointer | C++ signature |
|---|------------------|---------------|
| 0 | Serialize | `void (thiscall*)(HeritageGroup_CG*, Archive*)` |

### HeritageGroup_CG -- Functions

| function | VA | RVA | conv | C++ signature |
|----------|----|-----|------|---------------|
| __Dtor | 0x0047E300 | 0x07E300 | thiscall | `void HeritageGroup_CG::~HeritageGroup_CG(HeritageGroup_CG*)` |
| GetSX | 0x005C2B30 | 0x1C2B30 | thiscall | `Sex_CG* HeritageGroup_CG::GetSX(HeritageGroup_CG*, Sex_CG* result, UInt32 gender)` |

---

## Struct: Sex_CG

Per-gender appearance data for a heritage group.

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | vfptr | Vtbl* | Sex_CGVtbl* | vtable |
| 1 | name | PStringBase<Char> | PStringBase<Char> | |
| 2 | scaling | Int32 | int | |
| 3 | setup | UInt32 | unsigned int | model setup ID |
| 4 | soundTable | UInt32 | unsigned int | |
| 5 | iconImage | UInt32 | unsigned int | |
| 6 | objDesc | ObjDesc | ObjDesc | embedded |
| 7 | physicsTable | UInt32 | unsigned int | |
| 8 | motionTable | UInt32 | unsigned int | |
| 9 | combatTable | UInt32 | unsigned int | |
| 10 | basePalette | UInt32 | unsigned int | |
| 11 | skinPalSet | UInt32 | unsigned int | |
| 12 | mHairColorList | SmartArray<UInt32> | SmartArray<UInt32,1> | |
| 13 | mHairStyleList | SmartArray<HairStyle_CG> | SmartArray<HairStyle_CG,1> | |
| 14 | mEyeColorList | SmartArray<UInt32> | SmartArray<UInt32,1> | |
| 15 | mEyeStripList | SmartArray<EyesStrip_CG> | SmartArray<EyesStrip_CG,1> | |
| 16 | mNoseStripList | SmartArray<FaceStrip_CG> | SmartArray<FaceStrip_CG,1> | |
| 17 | mMouthStripList | SmartArray<FaceStrip_CG> | SmartArray<FaceStrip_CG,1> | |
| 18 | mHeadgearList | SmartArray<Style_CG> | SmartArray<Style_CG,1> | |
| 19 | mShirtList | SmartArray<Style_CG> | SmartArray<Style_CG,1> | |
| 20 | mPantsList | SmartArray<Style_CG> | SmartArray<Style_CG,1> | |
| 21 | mFootwearList | SmartArray<Style_CG> | SmartArray<Style_CG,1> | |
| 22 | mClothingColorsList | SmartArray<UInt32> | SmartArray<UInt32,1> | |

### Sex_CG::Vtbl

| # | function pointer | C++ signature |
|---|------------------|---------------|
| 0 | Serialize | `void (thiscall*)(Sex_CG*, Archive*)` |

### Sex_CG -- Functions

| function | VA | RVA | conv | C++ signature |
|----------|----|-----|------|---------------|
| __Dtor | 0x0047DAA0 | 0x07DAA0 | thiscall | `void Sex_CG::~Sex_CG(Sex_CG*)` |

---

## Struct: HairStyle_CG

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | vfptr | Vtbl* | HairStyle_CGVtbl* | vtable |
| 1 | iconImage | UInt32 | unsigned int | |
| 2 | bald | Byte | bool | 1 byte |
| 3 | alternateSetup | UInt32 | unsigned int | setup ID for bald variant |
| 4 | objDesc | ObjDesc | ObjDesc | embedded |

### HairStyle_CG::Vtbl

| # | function pointer | C++ signature |
|---|------------------|---------------|
| 0 | Serialize | `void (thiscall*)(HairStyle_CG*, Archive*)` |

### HairStyle_CG -- Functions

| function | VA | RVA | conv | C++ signature |
|----------|----|-----|------|---------------|
| __Ctor | 0x005BEB20 | 0x1BEB20 | thiscall | `void HairStyle_CG::HairStyle_CG(HairStyle_CG*)` |
| Serialize | 0x005BEB50 | 0x1BEB50 | thiscall | `void HairStyle_CG::Serialize(HairStyle_CG*, Archive*)` |

---

## Struct: Skill_CG

Per-skill cost record within a heritage group.

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | vfptr | Vtbl* | Skill_CGVtbl* | vtable |
| 1 | skillNum | Int32 | int | |
| 2 | normalCost | Int32 | int | credit cost for trained |
| 3 | primaryCost | Int32 | int | credit cost for specialized |

### Skill_CG::Vtbl

| # | function pointer | C++ signature |
|---|------------------|---------------|
| 0 | Serialize | `void (thiscall*)(Skill_CG*, Archive*)` |

### Skill_CG -- Functions

| function | VA | RVA | conv | C++ signature |
|----------|----|-----|------|---------------|
| __Ctor | 0x005BE4F0 | 0x1BE4F0 | thiscall | `void Skill_CG::Skill_CG(Skill_CG*)` |
| Serialize | 0x005BEA90 | 0x1BEA90 | thiscall | `void Skill_CG::Serialize(Skill_CG*, Archive*)` |

---

## Struct: EyesStrip_CG

Eye strip with optional bald variant.

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | vfptr | Vtbl* | EyesStrip_CGVtbl* | vtable |
| 1 | iconImage | UInt32 | unsigned int | normal icon |
| 2 | iconImage_Bald | UInt32 | unsigned int | bald-state icon |
| 3 | objDesc | ObjDesc | ObjDesc | normal appearance |
| 4 | objDesc_Bald | ObjDesc | ObjDesc | bald appearance |

### EyesStrip_CG::Vtbl

| # | function pointer | C++ signature |
|---|------------------|---------------|
| 0 | Serialize | `void (thiscall*)(EyesStrip_CG*, Archive*)` |

### EyesStrip_CG -- Functions

| function | VA | RVA | conv | C++ signature |
|----------|----|-----|------|---------------|
| operator= | 0x005BE5E0 | 0x1BE5E0 | thiscall | `EyesStrip_CG& EyesStrip_CG::operator=(const EyesStrip_CG&)` |
| __Ctor | 0x005BEBD0 | 0x1BEBD0 | thiscall | `void EyesStrip_CG::EyesStrip_CG(EyesStrip_CG*)` |
| Serialize | 0x005BEC00 | 0x1BEC00 | thiscall | `void EyesStrip_CG::Serialize(EyesStrip_CG*, Archive*)` |

---

## Struct: FaceStrip_CG

Nose or mouth strip (reused for both).

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | vfptr | Vtbl* | FaceStrip_CGVtbl* | vtable |
| 1 | iconImage | UInt32 | unsigned int | |
| 2 | objDesc | ObjDesc | ObjDesc | embedded |

### FaceStrip_CG::Vtbl

| # | function pointer | C++ signature |
|---|------------------|---------------|
| 0 | Serialize | `void (thiscall*)(FaceStrip_CG*, Archive*)` |

### FaceStrip_CG -- Functions

| function | VA | RVA | conv | C++ signature |
|----------|----|-----|------|---------------|
| __Ctor | 0x005BEC80 | 0x1BEC80 | thiscall | `void FaceStrip_CG::FaceStrip_CG(FaceStrip_CG*)` |
| Serialize | 0x005BECA0 | 0x1BECA0 | thiscall | `void FaceStrip_CG::Serialize(FaceStrip_CG*, Archive*)` |

---

## Struct: Style_CG

Clothing style entry (headgear, shirt, pants, footwear).

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | vfptr | Vtbl* | Style_CGVtbl* | vtable |
| 1 | name | PStringBase<Char> | PStringBase<Char> | |
| 2 | clothingTable | UInt32 | unsigned int | clothing table DAT ID |
| 3 | weenieDefault | UInt32 | unsigned int | |

### Style_CG::Vtbl

| # | function pointer | C++ signature |
|---|------------------|---------------|
| 0 | Serialize | `void (thiscall*)(Style_CG*, Archive*)` |

### Style_CG -- Functions

| function | VA | RVA | conv | C++ signature |
|----------|----|-----|------|---------------|
| operator= | 0x005BED30 | 0x1BED30 | thiscall | `Style_CG& Style_CG::operator=(const Style_CG&)` |

---

## Struct: Template_CG

Pre-built character template (profession preset).

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | vfptr | Vtbl* | Template_CGVtbl* | vtable |
| 1 | name | PStringBase<Char> | PStringBase<Char> | |
| 2 | iconImage | UInt32 | unsigned int | |
| 3 | titleID | UInt32 | unsigned int | |
| 4 | strength | Int32 | int | |
| 5 | endurance | Int32 | int | |
| 6 | coordination | Int32 | int | |
| 7 | quickness | Int32 | int | |
| 8 | focus | Int32 | int | |
| 9 | self | Int32 | int | |
| 10 | mNormalSkillsList | SmartArray<Int32> | SmartArray<Int32,1> | trained skill IDs |
| 11 | mPrimarySkillsList | SmartArray<Int32> | SmartArray<Int32,1> | specialized skill IDs |

### Template_CG::Vtbl

| # | function pointer | C++ signature |
|---|------------------|---------------|
| 0 | Serialize | `void (thiscall*)(Template_CG*, Archive*)` |

---

## Struct: gmCharGenMainUI

Top-level character-gen UI framework. Manages the wizard pages (heritage -> profession -> skills -> appearance -> town -> summary).

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | a0 | UIMainFramework | UIMainFramework | embedded base |
| 1 | a1 | gmNoticeHandler | gmNoticeHandler | embedded |
| 2 | m_pPlayerSystem | CPlayerSystem* | CPlayerSystem* | |
| 3 | m_rootField | UIElement* | UIElement* | |
| 4 | m_ProgressBar | UIElement* | UIElement* | |
| 5 | m_MainMenu | UIElement* | UIElement* | |
| 6 | m_pMasterPage | UIElement* | UIElement* | |
| 7 | m_pHeritagePage | gmCGHeritagePage* | gmCGHeritagePage* | |
| 8 | m_pProfessionPage | gmCGProfessionPage* | gmCGProfessionPage* | |
| 9 | m_pSkillsPage | gmCGSkillsPage* | gmCGSkillsPage* | |
| 10 | m_pAppearancePage | gmCGAppearancePage* | gmCGAppearancePage* | |
| 11 | m_pTownPage | gmCGTownPage* | gmCGTownPage* | |
| 12 | m_pSummaryPage | gmCGSummaryPage* | gmCGSummaryPage* | |
| 13 | m_pHeritageButton | UIElement_Button* | UIElement_Button* | |
| 14 | m_pProfessionButton | UIElement_Button* | UIElement_Button* | |
| 15 | m_pSkillsButton | UIElement_Button* | UIElement_Button* | |
| 16 | m_pAppearanceButton | UIElement_Button* | UIElement_Button* | |
| 17 | m_pTownButton | UIElement_Button* | UIElement_Button* | |
| 18 | m_pSummaryButton | UIElement_Button* | UIElement_Button* | |
| 19 | m_pLeftButton | UIElement_Button* | UIElement_Button* | |
| 20 | m_pRightButton | UIElement_Button* | UIElement_Button* | |
| 21 | m_pFinishButton | UIElement_Button* | UIElement_Button* | |
| 22 | m_pHelpButton | UIElement_Button* | UIElement_Button* | |
| 23 | m_pExitButton | UIElement_Button* | UIElement_Button* | |
| 24 | m_pRandomButton | UIElement_Button* | UIElement_Button* | |
| 25 | m_eProgressState | ECGProgress | ECGProgress | current wizard page |
| 26 | m_bAwaitingCharSetForLogin | Byte | bool | 1 byte |
| 27 | m_uiExitContext | UInt32 | unsigned int | dialog context cookie |
| 28 | m_uiPleaseWaitContext | UInt32 | unsigned int | |
| 29 | m_uiErrorMessageContext | UInt32 | unsigned int | |
| 30 | m_uiCreditWarningContext | UInt32 | unsigned int | |
| 31 | m_uiRandomizeWarningContext | UInt32 | unsigned int | |
| 32 | m_uiToDRequiredMessage | UInt32 | unsigned int | Throne of Destiny required msg |

### gmCharGenMainUI -- Functions

| function | VA | RVA | conv | C++ signature |
|----------|----|-----|------|---------------|
| __Ctor | 0x004E8B40 | 0x0E8B40 | thiscall | `void gmCharGenMainUI::gmCharGenMainUI(gmCharGenMainUI*)` |
| CloseRandomizeWarningDialog | 0x004E9090 | 0x0E9090 | thiscall | `bool gmCharGenMainUI::CloseRandomizeWarningDialog(gmCharGenMainUI*, bool i_bConfirm)` |
| Create | 0x004E9070 | 0x0E9070 | cdecl | `UIMainFramework* gmCharGenMainUI::Create()` -- static |
| DoExit | 0x004E92E0 | 0x0E92E0 | thiscall | `bool gmCharGenMainUI::DoExit(gmCharGenMainUI*)` |
| DoFinish | 0x004E9E00 | 0x0E9E00 | thiscall | `bool gmCharGenMainUI::DoFinish(gmCharGenMainUI*, bool _bCreditCheck)` |
| DoRandom | 0x004E8A00 | 0x0E8A00 | thiscall | `void gmCharGenMainUI::DoRandom(gmCharGenMainUI*)` |
| ListenToElementMessage | 0x004EA0E0 | 0x0EA0E0 | thiscall | `UIElementMessageListenResult gmCharGenMainUI::ListenToElementMessage(gmCharGenMainUI*, UIElementMessageInfo*)` |
| ListenToGlobalMessage | 0x004E9C90 | 0x0E9C90 | thiscall | `void gmCharGenMainUI::ListenToGlobalMessage(gmCharGenMainUI*, unsigned int, int)` |
| MakeCreditWarningDialog | 0x004E9500 | 0x0E9500 | thiscall | `bool gmCharGenMainUI::MakeCreditWarningDialog(gmCharGenMainUI*)` |
| MakeErrorMessageDialog | 0x004E9940 | 0x0E9940 | thiscall | `bool gmCharGenMainUI::MakeErrorMessageDialog(gmCharGenMainUI*, StringInfo*)` |
| MakeRandomizeWarningDialog | 0x004E9720 | 0x0E9720 | thiscall | `bool gmCharGenMainUI::MakeRandomizeWarningDialog(gmCharGenMainUI*)` |
| MakeToDWarningDialog | 0x004E9AD0 | 0x0E9AD0 | thiscall | `bool gmCharGenMainUI::MakeToDWarningDialog(gmCharGenMainUI*)` |
| RecvNotice_CharGenVerificationResponse | 0x004E9CC0 | 0x0E9CC0 | thiscall | `void gmCharGenMainUI::RecvNotice_CharGenVerificationResponse(gmCharGenMainUI*, CG_VERIFICATION_RESPONSE)` |
| RecvNotice_CloseDialog | 0x004EA410 | 0x0EA410 | thiscall | `void gmCharGenMainUI::RecvNotice_CloseDialog(gmCharGenMainUI*, unsigned int, PropertyCollection*)` |
| Register | 0x004E90D0 | 0x0E90D0 | cdecl | `void gmCharGenMainUI::Register(unsigned int mode)` -- static |
| SetProgressState | 0x004E86A0 | 0x0E86A0 | thiscall | `void gmCharGenMainUI::SetProgressState(gmCharGenMainUI*, ECGProgress)` |
| Update | 0x004E90F0 | 0x0E90F0 | thiscall | `void gmCharGenMainUI::Update(gmCharGenMainUI*)` |

---

## Struct: gmCGHeritagePage

Heritage selection page; one button per race.

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | a0 | UIElement_Field | UIElement_Field | embedded base |
| 1 | a1 | gmNoticeHandler | gmNoticeHandler | |
| 2 | m_pPlayerSystem | CPlayerSystem* | CPlayerSystem* | |
| 3 | m_pMainFramework | gmCharGenMainUI* | gmCharGenMainUI* | |
| 4..17 | m_p*Button (14) | UIElement_Button* | UIElement_Button* | Alu/Ghu/Sho/Via/Shad/Pen/Gear/Und/Emp/AunT/Lug/Olthoi/OlthoiAcid buttons |
| 18 | m_pText | UIElement_Text* | UIElement_Text* | |
| 19 | m_pBackground | UIElement* | UIElement* | |

### gmCGHeritagePage -- Functions

| function | VA | RVA | conv | C++ signature |
|----------|----|-----|------|---------------|
| InitializePage | 0x00483DD0 | 0x083DD0 | thiscall | `void gmCGHeritagePage::InitializePage(gmCGHeritagePage*, gmCharGenMainUI*)` |
| Register | 0x004835B0 | 0x0835B0 | cdecl | `void gmCGHeritagePage::Register()` -- static |

---

## Struct: gmCGProfessionPage

Attribute-allocation page (6 sliders + profession preset).

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | a0 | UIElement_Field | UIElement_Field | embedded base |
| 1 | a1 | gmNoticeHandler | gmNoticeHandler | |
| 2 | m_pPlayerSystem | CPlayerSystem* | CPlayerSystem* | |
| 3 | m_pMainFramework | gmCharGenMainUI* | gmCharGenMainUI* | |
| 4 | m_pAvailableValue | UIElement_Text* | UIElement_Text* | |
| 5 | m_pHealthValue | UIElement_Text* | UIElement_Text* | |
| 6 | m_pStaminaValue | UIElement_Text* | UIElement_Text* | |
| 7 | m_pManaValue | UIElement_Text* | UIElement_Text* | |
| 8 | m_pTextBox | UIElement_Text* | UIElement_Text* | |
| 9 | m_pCurProfButton | UIElement_Button* | UIElement_Button* | |
| 10 | m_tSliderArray[7] | fixed int[7] | int[7] | array of tagSlider (each 5 ptrs + 1 bool) |

#### gmCGProfessionPage::tagSlider sub-struct

| # | field | C# type | notes |
|---|-------|---------|-------|
| 0 | pAttribField | UIElement* | |
| 1 | pLockButton | UIElement_Button* | |
| 2 | pAttribText | UIElement_Text* | |
| 3 | pSlider | UIElement_Scrollbar* | |
| 4 | pAttibValue | UIElement_Text* | (typo in original: pAttib) |
| 5 | bLocked | Byte | bool |

### gmCGProfessionPage -- Functions

| function | VA | RVA | conv | C++ signature |
|----------|----|-----|------|---------------|
| InitializePage | 0x00483110 | 0x083110 | thiscall | `void gmCGProfessionPage::InitializePage(gmCGProfessionPage*, gmCharGenMainUI*)` |
| Register | 0x00482550 | 0x082550 | cdecl | `void gmCGProfessionPage::Register()` -- static |

---

## Struct: gmCGSkillsPage

Skill-training page with a scrollable listbox.

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | a0 | UIElement_Field | UIElement_Field | |
| 1 | a1 | gmNoticeHandler | gmNoticeHandler | |
| 2 | m_tConstInit | tagSkillRecord | tagSkillRecord | const-init template record |
| 3 | m_pSpecEntry | UIElement* | UIElement* | |
| 4 | m_pTrainedEntry | UIElement* | UIElement* | |
| 5 | m_pUseableUntrainedEntry | UIElement* | UIElement* | |
| 6 | m_pUnuseableUntrainedEntry | UIElement* | UIElement* | |
| 7 | m_pCreditsMeter | UIElement_Text* | UIElement_Text* | |
| 8 | m_pInfoBoxTitle | UIElement_Text* | UIElement_Text* | |
| 9 | m_pInfoBoxText | UIElement_Text* | UIElement_Text* | |
| 10 | m_pPlayerSystem | CPlayerSystem* | CPlayerSystem* | |
| 11 | m_pMainFramework | gmCharGenMainUI* | gmCharGenMainUI* | |
| 12 | m_pSkillsListBox | UIElement_ListBox* | UIElement_ListBox* | |
| 13 | m_hashSkills | HashTable<UInt32, tagSkillRecord> | HashTable<...> | keyed by skill ID |

#### gmCGSkillsPage::tagSkillRecord sub-struct

| # | field | C# type | notes |
|---|-------|---------|-------|
| 0 | pEntry | UIElement* | |
| 1 | pUpCostText | UIElement_Text* | |
| 2 | pDownCostText | UIElement_Text* | |
| 3 | pSkillLevelText | UIElement_Text* | |
| 4 | pSkillUpButton | UIElement_Button* | |
| 5 | pSkillDownButton | UIElement_Button* | |
| 6 | strName | PStringBase<UInt16> | Unicode name |
| 7 | strDesc | PStringBase<UInt16> | |
| 8 | strFormula | PStringBase<UInt16> | |
| 9 | iSkillID | int | |
| 10 | iSkillLevel | int | |
| 11 | iTrainCost | int | |
| 12 | iSpecCost | int | |
| 13 | iMinlevel | int | |
| 14 | bUntrainable | Byte | bool |
| 15 | bUnspecializable | Byte | bool |
| 16 | saCurClass | SKILL_ADVANCEMENT_CLASS | |
| 17 | formSkill | SkillFormula | |

### gmCGSkillsPage -- Functions

| function | VA | RVA | conv | C++ signature |
|----------|----|-----|------|---------------|
| InitializePage | 0x00482190 | 0x082190 | thiscall | `void gmCGSkillsPage::InitializePage(gmCGSkillsPage*, gmCharGenMainUI*)` |
| PostInit | 0x00480750 | 0x080750 | thiscall | `void gmCGSkillsPage::PostInit(gmCGSkillsPage*)` |
| Register | 0x00481B80 | 0x081B80 | cdecl | `void gmCGSkillsPage::Register()` -- static |

---

## Struct: gmCGAppearancePage

Appearance customization page (face strips, hair, clothing, 3D viewport, shade scroll).

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

(Fields abbreviated; full list in source.)

Key fields:

| field | C# type | notes |
|-------|---------|-------|
| a0 | UIElement_Field | embedded base |
| a1 | gmNoticeHandler | |
| m_pPlayerSystem | CPlayerSystem* | |
| m_pMainFramework | gmCharGenMainUI* | |
| m_pViewport | UIElement_Viewport* | 3D preview viewport |
| m_p3DView | gmCG3DView* | 3D view controller |
| m_eRotateDir | ERotateDirection | current rotation direction |
| m_eCurType | EType | face or clothes mode |
| m_tChoices[9] | fixed int[9] | array of tagChoices |
| m_eCurPart | EParts | current selected part |
| m_tColorWheel[9] | fixed int[9] | array of tagColorWheel |
| m_eGender | EGender | |
| m_LastHeritageGroup | UInt32 | previous heritage for dirty-check |

#### gmCGAppearancePage::tagChoices sub-struct

| field | C# type | notes |
|-------|---------|-------|
| iNumChoices | int | |
| iCurrentChoice | int | |
| iNumColors | int | |
| iCurrentColor | int | |
| dShade | Double | 8-byte double |

#### gmCGAppearancePage::tagColorWheel sub-struct

| field | C# type | notes |
|-------|---------|-------|
| iRed | UInt32 | |
| iGreen | UInt32 | |
| iBlue | UInt32 | |
| pColor | UIElement* | |
| pPointer | UIElement* | |
| pGraphic | Graphic* | |
| ePart | EParts | |

### gmCGAppearancePage -- Functions

| function | VA | RVA | conv | C++ signature |
|----------|----|-----|------|---------------|
| DynamicCast | 0x0047CBC0 | 0x07CBC0 | thiscall | `UIElement* gmCGAppearancePage::DynamicCast(gmCGAppearancePage*, unsigned int)` |
| GetUIElementType | 0x0047CBE0 | 0x07CBE0 | thiscall | `unsigned int gmCGAppearancePage::GetUIElementType(gmCGAppearancePage*)` |
| InitializePage | 0x00480180 | 0x080180 | thiscall | `void gmCGAppearancePage::InitializePage(gmCGAppearancePage*, gmCharGenMainUI*)` |
| ListenToElementMessage | 0x0047F2E0 | 0x07F2E0 | thiscall | `UIElementMessageListenResult gmCGAppearancePage::ListenToElementMessage(gmCGAppearancePage*, UIElementMessageInfo*)` |
| ListenToGlobalMessage | 0x0047D280 | 0x07D280 | thiscall | `void gmCGAppearancePage::ListenToGlobalMessage(gmCGAppearancePage*, unsigned int, int)` |
| PostInit | 0x0047CB80 | 0x07CB80 | thiscall | `void gmCGAppearancePage::PostInit(gmCGAppearancePage*)` |
| RecvNotice_PlayerObjDescChanged | 0x0047CBF0 | 0x07CBF0 | thiscall | `void gmCGAppearancePage::RecvNotice_PlayerObjDescChanged(gmCGAppearancePage*)` |
| Register | 0x0047D840 | 0x07D840 | cdecl | `void gmCGAppearancePage::Register()` -- static |

---

## Struct: gmCGTownPage

Starting town selection page.

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | a0 | UIElement_Field | UIElement_Field | |
| 1 | a1 | gmNoticeHandler | gmNoticeHandler | |
| 2 | m_pPlayerSystem | CPlayerSystem* | CPlayerSystem* | |
| 3 | m_pMainFramework | gmCharGenMainUI* | gmCharGenMainUI* | |
| 4 | m_pSanamarButton | UIElement_Button* | UIElement_Button* | |
| 5 | m_pHoltButton | UIElement_Button* | UIElement_Button* | |
| 6 | m_pYaraqButton | UIElement_Button* | UIElement_Button* | |
| 7 | m_pShoushiButton | UIElement_Button* | UIElement_Button* | |
| 8 | m_pTextBox | UIElement_Text* | UIElement_Text* | |
| 9 | m_eCurTown | ETown | ETown | |

### gmCGTownPage -- Functions

| function | VA | RVA | conv | C++ signature |
|----------|----|-----|------|---------------|
| Create | 0x0047C4C0 | 0x07C4C0 | cdecl | `UIElement* gmCGTownPage::Create(LayoutDesc*, ElementDesc*)` -- static |
| DynamicCast | 0x0047C490 | 0x07C490 | thiscall | `UIElement* gmCGTownPage::DynamicCast(gmCGTownPage*, unsigned int)` |
| GetUIElementType | 0x0047C4B0 | 0x07C4B0 | thiscall | `unsigned int gmCGTownPage::GetUIElementType(gmCGTownPage*)` |
| InitializePage | 0x0047CA80 | 0x07CA80 | thiscall | `void gmCGTownPage::InitializePage(gmCGTownPage*, gmCharGenMainUI*)` |
| ListenToElementMessage | 0x0047C830 | 0x07C830 | thiscall | `UIElementMessageListenResult gmCGTownPage::ListenToElementMessage(gmCGTownPage*, UIElementMessageInfo*)` |
| Register | 0x0047C580 | 0x07C580 | cdecl | `void gmCGTownPage::Register()` -- static |
| SetTownString | 0x0047C5A0 | 0x07C5A0 | thiscall | `void gmCGTownPage::SetTownString(gmCGTownPage*, ETown)` |

---

## Struct: gmCGSummaryPage

Final summary page; player enters name and confirms.

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | a0 | UIElement_Field | UIElement_Field | |
| 1 | a1 | gmNoticeHandler | gmNoticeHandler | |
| 2 | m_pPlayerSystem | CPlayerSystem* | CPlayerSystem* | |
| 3 | m_pMainFramework | gmCharGenMainUI* | gmCharGenMainUI* | |
| 4 | m_pSummaryListbix | UIElement_ListBox* | UIElement_ListBox* | (typo in original) |
| 5 | m_pNameText | UIElement_Text* | UIElement_Text* | name entry field |
| 6 | m_pHowToText | UIElement_Text* | UIElement_Text* | |
| 7 | m_pScoll | UIElement_Scrollbar* | UIElement_Scrollbar* | (typo: pScoll) |
| 8 | m_pViewport | UIElement_Viewport* | UIElement_Viewport* | |
| 9 | m_p3DView | gmCG3DView* | gmCG3DView* | |
| 10 | m_bNameEntered | Byte | bool | |
| 11 | m_uiErrorMessageContext | UInt32 | unsigned int | |

### gmCGSummaryPage -- Functions

| function | VA | RVA | conv | C++ signature |
|----------|----|-----|------|---------------|
| __Ctor | 0x0047B030 | 0x07B030 | thiscall | `void gmCGSummaryPage::gmCGSummaryPage(gmCGSummaryPage*, LayoutDesc*, ElementDesc*)` |
| Create | 0x0047B110 | 0x07B110 | cdecl | `UIElement* gmCGSummaryPage::Create(LayoutDesc*, ElementDesc*)` -- static |
| DoNameLimitDialog | 0x0047C140 | 0x07C140 | thiscall | `void gmCGSummaryPage::DoNameLimitDialog(gmCGSummaryPage*)` |
| DynamicCast | 0x0047B0A0 | 0x07B0A0 | thiscall | `UIElement* gmCGSummaryPage::DynamicCast(gmCGSummaryPage*, unsigned int)` |
| GetUIElementType | 0x0047B0C0 | 0x07B0C0 | thiscall | `unsigned int gmCGSummaryPage::GetUIElementType(gmCGSummaryPage*)` |
| InitializePage | 0x0047BFB0 | 0x07BFB0 | thiscall | `void gmCGSummaryPage::InitializePage(gmCGSummaryPage*, gmCharGenMainUI*)` |
| ListenToElementMessage | 0x0047C300 | 0x07C300 | thiscall | `UIElementMessageListenResult gmCGSummaryPage::ListenToElementMessage(gmCGSummaryPage*, UIElementMessageInfo*)` |
| PostInit | 0x0047B0D0 | 0x07B0D0 | thiscall | `void gmCGSummaryPage::PostInit(gmCGSummaryPage*)` |
| RecvNotice_CloseDialog | 0x0047B140 | 0x07B140 | thiscall | `void gmCGSummaryPage::RecvNotice_CloseDialog(gmCGSummaryPage*, unsigned int, PropertyCollection*)` |
| SetHowToText | 0x0047B1E0 | 0x07B1E0 | thiscall | `void gmCGSummaryPage::SetHowToText(gmCGSummaryPage*)` |
| SetSummaryText | 0x0047B590 | 0x07B590 | thiscall | `void gmCGSummaryPage::SetSummaryText(gmCGSummaryPage*)` |
| Update | 0x0047BE60 | 0x07BE60 | thiscall | `void gmCGSummaryPage::Update(gmCGSummaryPage*)` |

---

## Struct: gmCG3DView

Manages the 3D character preview viewport shown on appearance and summary pages.

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | m_pPlayerSystem | CPlayerSystem* | CPlayerSystem* | |
| 1 | m_pViewport | UIElement_Viewport* | UIElement_Viewport* | |
| 2 | m_pPlayerObject | CPhysicsObj* | CPhysicsObj* | |
| 3 | m_pbgObject | CPhysicsObj* | CPhysicsObj* | background object |
| 4 | m_didAnimation | UInt32 | unsigned int | animation DID |
| 5 | m_didAnimationRest | UInt32 | unsigned int | rest animation DID |
| 6 | m_didAnimArray[5] | fixed int[5] | int[5] | additional animation DIDs |
| 7 | m_dLastAnimTime | Double | double | 8 bytes |
| 8 | m_bgSetupID | UInt32 | unsigned int | background setup ID |
| 9 | m_alternateSetupID | UInt32 | unsigned int | alternate (bald/variant) setup |
| 10 | m_fHeading | Single | float | |
| 11 | m_SetupID | UInt32 | unsigned int | current player setup ID |
| 12 | m_vectPosition | Vector3 | Vector3 | camera position |
| 13 | m_vectDirection | Vector3 | Vector3 | camera direction |

### gmCG3DView -- Functions

| function | VA | RVA | conv | C++ signature |
|----------|----|-----|------|---------------|
| __Ctor | 0x004EF310 | 0x0EF310 | thiscall | `void gmCG3DView::gmCG3DView(gmCG3DView*)` |
| Initialize | 0x004EF3F0 | 0x0EF3F0 | thiscall | `void gmCG3DView::Initialize(gmCG3DView*, UIElement_Viewport*)` |
| SetCamera | 0x004EF240 | 0x0EF240 | thiscall | `void gmCG3DView::SetCamera(gmCG3DView*, AC1Legacy::Vector3*, AC1Legacy::Vector3*)` |
| SetPlayerHeading | 0x004EF220 | 0x0EF220 | thiscall | `void gmCG3DView::SetPlayerHeading(gmCG3DView*, float _fHeading)` |
| StartAnimation | 0x004EF290 | 0x0EF290 | thiscall | `void gmCG3DView::StartAnimation(gmCG3DView*)` |
| StopAnimation | 0x004EF2D0 | 0x0EF2D0 | thiscall | `void gmCG3DView::StopAnimation(gmCG3DView*)` |
| Update | 0x004EF660 | 0x0EF660 | thiscall | `void gmCG3DView::Update(gmCG3DView*)` |

---

## Notes / Gotchas

- **`Method_CG` and `AdvancedMethod_CG` are empty enums** -- no declared members. They appear as fields in `CharGenState` but carry no values; treat as opaque UInt32 placeholders.
- **`CharGenState.setupID`** (field 63) is the model setup ID for the character being created -- directly relevant to the bridge's Phase 5 `setup_id` pipeline. `GetSetupID` (VA 0x005C6A70) returns it as an `IDClass`.
- **`ACCharGenData.GetHG`** + **`HeritageGroup_CG.GetSX`** are the two-hop lookup path to reach a `Sex_CG` record by `(heritage, gender)` pair -- needed to resolve face strips, hair, clothing setup IDs.
- **`ACCharGenData.FormatName`** (VA 0x005BE6A0) is cdecl/static -- name formatter takes a raw `char*`. Useful for the autonomous login script to validate a name before sending.
- **Dual `VerifyCharacterGenerationResult`**: one `thiscall` instance method (VA 0x005C90C0) and one `cdecl` static (VA 0x005C89D0, takes `ACCharGenResult*` explicitly). The static one is the server-side validation path.
- **`gmCG3DView`** fields `m_vectPosition`/`m_vectDirection` + `SetCamera` are the chargen-screen camera; completely separate from the in-game `SmartBox.viewer` path -- no overlap with the bridge camera contract.
- **`gmCGSummaryPage.m_pSummaryListbix`** -- original field has a typo (`Listbix` instead of `Listbox`); preserved faithfully.
- **`gmCharGenMainUI.RecvNotice_CharGenVerificationResponse`** (VA 0x004E9CC0) is how the UI learns of server CG responses -- this is the hook point to detect when a character creation succeeded or failed a name check.
