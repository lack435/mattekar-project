#pragma once

#include "AcUiModel.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "UObject/ObjectMacros.h"
#include "AcUiAppraisalTypes.generated.h"

/**
 * What UAcUiAppraisals hands to mods. These are published (docs/ui-mods.md): values and fields are only ever added, and
 * a mod must not have to know the internal models they are filled from. Every optional group or field carries an
 * explicit b*Known flag because zero is a legitimate value ("unknown" is never zero).
 */

/** How an appraisal request ended. */
UENUM(BlueprintType)
enum class EAcUiAppraisalStatus : uint8
{
	/** The server answered with a successful appraisal. */
	Succeeded,
	/**
	 * The server answered, but the character failed to assess the object. Some fields (such as a creature's level or
	 * name) may still be known.
	 */
	Failed,
	/** No answer arrived in time. */
	TimedOut,
	/** The object is no longer known to the session, or the character portaled or left the world. */
	Gone
};

/** Kind of wield requirement on an item (STypeInt 158 / 270 / 273 / 276). */
UENUM(BlueprintType)
enum class EAcUiWieldRequirementKind : uint8
{
	Unknown,
	Skill,
	BaseSkill,
	Attribute,
	BaseAttribute,
	Vital,
	BaseVital,
	Level,
	Training,
	Property,
	BaseProperty,
	CreatureType,
	Heritage
};

/** Which rating an entry in FAcUiAppraisalItem::Ratings represents. */
UENUM(BlueprintType)
enum class EAcUiAppraisalRatingKind : uint8
{
	Damage,
	DamageResist,
	Crit,
	CritResist,
	CritDamage,
	CritDamageResist,
	HealBoost,
	NetherResist,
	LifeResist,
	Vitality,
	PkDamage,
	PkDamageResist,
	Overpower,
	OverpowerReduction
};

/** One spell listed on an appraised item (either a built-in item spell or an active enchantment on it). */
USTRUCT(BlueprintType)
struct FAcUiAppraisalSpell
{
	GENERATED_BODY()

	/** Client SpellId (with the active-enchantment wire bit stripped; can be passed to UAcUiPlayer::FindSpell). */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") int64 SpellId = 0;
	/** Display name when the client knows the spell, else empty. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") FString Name;
	/** True for an active enchantment cast on the item; false for one of the item's own built-in spells. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bEnchantment = false;
};

/** One wield requirement on an appraised item (slots 1 to 4). */
USTRUCT(BlueprintType)
struct FAcUiAppraisalRequirement
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal")
	EAcUiWieldRequirementKind Kind = EAcUiWieldRequirementKind::Unknown;
	/** Raw game requirement kind (STypeInt 158 / 270 / 273 / 276). */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") int32 RawKind = 0;
	/** Skill, attribute, vital, heritage, or property id (0 when unused, such as Level). */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") int32 StatId = 0;
	/** Required value (level, skill level, training tier 2=Trained/3=Specialized, creature type, etc.). */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") int32 Difficulty = 0;
	/** Resolved name of the required skill, attribute, vital, heritage, or standing when known. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") FString Name;
};

/** One item rating (Damage, Crit, Damage Resist, etc.). */
USTRUCT(BlueprintType)
struct FAcUiAppraisalRating
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal")
	EAcUiAppraisalRatingKind Kind = EAcUiAppraisalRatingKind::Damage;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") int32 Value = 0;
};

/** Armor level and damage-type protections of an appraised item. */
USTRUCT(BlueprintType)
struct FAcUiAppraisalArmor
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bArmorLevelKnown = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") int32 ArmorLevel = 0;
	/** True when the eight damage-type protection modifiers below were sent by the server. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bProtectionsKnown = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") float Slash = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") float Pierce = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") float Bludgeon = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") float Cold = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") float Fire = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") float Acid = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") float Electric = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") float Nether = 0.0f;
};

/** Weapon and caster numbers of an appraised item. */
USTRUCT(BlueprintType)
struct FAcUiAppraisalWeapon
{
	GENERATED_BODY()

	/** True when the core weapon profile (DamageType, WeaponSkill, Damage, Speed, Variance, DamageMod, OffenseMod) was sent. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bKnown = false;
	/** Damage type bitmask (1 Slash, 2 Pierce, 4 Bludgeon, 8 Cold, 16 Fire, 32 Acid, 64 Electric, 1024 Nether). */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") int32 DamageType = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") int32 WeaponSkill = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bWeaponTypeKnown = false;
	/** Weapon subtype (STypeInt 353: 1 Unarmed, 2 Sword, ..., 10 Thrown). */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") int32 WeaponType = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") int32 Damage = 0;
	/** Weapon time (lower is faster). */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") int32 Speed = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") float DamageVariance = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") float DamageMod = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") float OffenseMod = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bDefenseKnown = false;
	/** Melee defense modifier (present on weapons, casters, and shields independently of bKnown). */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") float DefenseMod = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bMissileDefenseKnown = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") float MissileDefenseMod = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bMagicDefenseKnown = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") float MagicDefenseMod = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bManaConversionKnown = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") float ManaConversionMod = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bElementalDamageKnown = false;
	/** Caster elemental damage multiplier (e.g. 1.16 for +16% vs monsters). */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") float ElementalDamageMod = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bElementalDamageBonusKnown = false;
	/** Flat elemental damage bonus (STypeInt 204). */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") int32 ElementalDamageBonus = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bCasterDamageTypeKnown = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") int32 CasterDamageType = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bMaxRangeKnown = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") int32 MaxRangeYards = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bAmmoTypeKnown = false;
	/** Missile ammunition type mask (0 when known to be a non-missile item). */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") int32 AmmoType = 0;
};

/** Spells, mana, and spellcraft of an appraised item. */
USTRUCT(BlueprintType)
struct FAcUiAppraisalMagic
{
	GENERATED_BODY()

	/**
	 * True when the item's spell list was read: an empty Spells array with bSpellsKnown true means the item genuinely
	 * has no spells; bSpellsKnown false means the spells were not read or the appraisal failed.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bSpellsKnown = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bSpellsTruncated = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") TArray<FAcUiAppraisalSpell> Spells;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bManaKnown = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") int32 CurrentMana = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bMaxManaKnown = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") int32 MaxMana = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bSpellcraftKnown = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") int32 Spellcraft = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bManaRateKnown = false;
	/** Seconds per point of mana drained (1 point per N seconds). */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") int32 ManaRateSeconds = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bManaCostKnown = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") int32 ManaCost = 0;
};

/** Wield, activation, use, and level requirements of an appraised item. */
USTRUCT(BlueprintType)
struct FAcUiAppraisalRequirements
{
	GENERATED_BODY()

	/** True when the item's restriction group was read (empty Wield with bKnown true means no wield requirements). */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bKnown = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") TArray<FAcUiAppraisalRequirement> Wield;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bArcaneLoreKnown = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") int32 ArcaneLore = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bActivationSkillKnown = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") int32 ActivationSkillId = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") int32 ActivationSkillLevel = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") FString ActivationSkillName;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bMinLevelKnown = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") int32 MinLevel = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bMaxLevelKnown = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") int32 MaxLevel = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bUseLevelKnown = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") int32 UseLevel = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bUseSkillKnown = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") int32 UseSkillId = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") int32 UseSkillLevel = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") FString UseSkillName;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bSpecializedSkillKnown = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") int32 SpecializedSkillId = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") FString SpecializedSkillName;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bAllegianceRankKnown = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") int32 AllegianceRank = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bHeritageKnown = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") FString HeritageName;
};

/** General item properties of an appraised item. */
USTRUCT(BlueprintType)
struct FAcUiAppraisalItem
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bValueKnown = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") int32 Value = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bBurdenKnown = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") int32 Burden = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bWorkmanshipKnown = false;
	/** Workmanship value (for salvage bags, sum across SalvagedCount items). */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") int32 Workmanship = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bMaterialKnown = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") int32 MaterialId = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") FString MaterialName;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bTinkersKnown = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") int32 TinkerCount = 0;
	/** True when uses (remaining or unlimited) are known; false when the server left uses unknown. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bUsesKnown = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bUnlimitedUses = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") int32 UsesRemaining = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bEquipmentSetKnown = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") int32 EquipmentSetId = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") FString EquipmentSetName;
	/** True when ratings were read (empty Ratings with bRatingsKnown true means the item has no ratings). */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bRatingsKnown = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") TArray<FAcUiAppraisalRating> Ratings;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bImbuesKnown = false;
	/** Bitmask of imbued effects (STypeInt 179 | 303..306). */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") int64 ImbuedEffects = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") FString ImbueDescription;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bItemLevelKnown = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") int32 ItemLevel = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") int32 ItemMaxLevel = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bRareKnown = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") int32 RareId = 0;
	/** True when the boolean item flags below (bCannotBeSold, bRetained, bDyeable, bIvoryable, bUnenchantable) were read. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bPropertiesKnown = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bCannotBeSold = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bRetained = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bDyeable = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bIvoryable = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bUnenchantable = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bBondedKnown = false;
	/** 1 Bonded, -1 Dropped on Death, -2 Destroyed on Death. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") int32 Bonded = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bAttunedKnown = false;
	/** 1 or 2 Attuned. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") int32 Attuned = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bSalvagedCountKnown = false;
	/** Number of items combined into a salvage bag (STypeInt 170). */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") int32 SalvagedCount = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bEquipLocationsKnown = false;
	/** Valid equip location bitmask. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") int64 EquipLocations = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bSlayerKnown = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") FString Slayer;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bInscriptionKnown = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") FString Inscription;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") FString ScribeName;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bDescriptionKnown = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") FString Description;
};

/** Creature or player fields of an appraised object (mirrors FAcUiAppraisal's creature surface). */
USTRUCT(BlueprintType)
struct FAcUiAppraisalCreature
{
	GENERATED_BODY()

	/** True when the server sent creature vitals (Health, HealthMax). */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bKnown = false;
	/** True when the creature profile is a player character rather than a monster or NPC. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bCharacter = false;
	/** True when the server sent Level (may be true even when Status is Failed). */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bLevelKnown = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") int32 Level = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") int32 Health = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") int32 HealthMax = 0;
	/** True when Stamina, Mana, and the six primary attributes below were sent. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bAttributesKnown = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") int32 Stamina = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") int32 StaminaMax = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") int32 Mana = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") int32 ManaMax = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") int64 Strength = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") int64 Endurance = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") int64 Coordination = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") int64 Quickness = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") int64 Focus = 0;
	/** Self attribute (named SelfAttribute because Blueprint reserves the pin name Self). */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") int64 SelfAttribute = 0;
	/** Player or creature examine lines in retail's order. Display only. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") TArray<FAcUiExamineEntry> Examine;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bExamineTruncated = false;
};

/** Full appraisal result handed to mods by UAcUiAppraisals::GetCached and OnAppraisalFinished. */
USTRUCT(BlueprintType)
struct FAcUiAppraisalResult
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") int64 Iid = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal")
	EAcUiAppraisalStatus Status = EAcUiAppraisalStatus::Failed;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bNameKnown = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") FString Name;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bItemTypeKnown = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") int64 ItemType = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") FAcUiAppraisalItem Item;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") FAcUiAppraisalWeapon Weapon;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") FAcUiAppraisalArmor Armor;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") FAcUiAppraisalMagic Magic;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") FAcUiAppraisalRequirements Requirements;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") FAcUiAppraisalCreature Creature;
	/**
	 * True when raw server property tables are carried on this result (native backend replies) and can be queried via
	 * UAcUiAppraisals::FindIntProperty / FindInt64Property / FindFloatProperty / FindStringProperty / FindBoolProperty.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Appraisal") bool bRawPropertiesKnown = false;

	// Raw property tables copied from the native appraisal profile: UPROPERTY() without BlueprintReadOnly keeps Break
	// compact while ensuring Blueprint's reflected struct copies preserve every entry.
	UPROPERTY()
	TMap<int32, int32> RawIntProperties;
	UPROPERTY()
	TMap<int32, int64> RawInt64Properties;
	UPROPERTY()
	TMap<int32, float> RawFloatProperties;
	UPROPERTY()
	TMap<int32, FString> RawStringProperties;
	UPROPERTY()
	TMap<int32, bool> RawBoolProperties;
};
