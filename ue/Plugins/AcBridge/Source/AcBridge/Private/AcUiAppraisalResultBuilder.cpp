#include "AcUiAppraisals.h"

#include "AcBookCodePage.h"
#include "AcBridgeSubsystem.h"
#include "AcCharacterModel.h"
#include "AcItemTooltipText.h"
#include "AcLobbyDomain.h"
#include "AcMagicModel.h"
#include "AcNativeItemDetailProjection.h"
#include "AcNativeUiEvent.h"
#include "AcUiInventoryModel.h"
#include "AcUiModel.h"
#include "Math/UnrealMathUtility.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

static bool AcIsValidAppraisalResultId(int64 Iid)
{
	return Iid > 0 && Iid <= 0xFFFFFFFFll;
}

static EAcUiWieldRequirementKind AcWieldRequirementKindOf(int32 RawKind)
{
	switch (RawKind)
	{
	case 1: return EAcUiWieldRequirementKind::Skill;
	case 2: return EAcUiWieldRequirementKind::BaseSkill;
	case 3: return EAcUiWieldRequirementKind::Attribute;
	case 4: return EAcUiWieldRequirementKind::BaseAttribute;
	case 5: return EAcUiWieldRequirementKind::Vital;
	case 6: return EAcUiWieldRequirementKind::BaseVital;
	case 7: return EAcUiWieldRequirementKind::Level;
	case 8: return EAcUiWieldRequirementKind::Training;
	case 9: return EAcUiWieldRequirementKind::Property;
	case 10: return EAcUiWieldRequirementKind::BaseProperty;
	case 11: return EAcUiWieldRequirementKind::CreatureType;
	case 12: return EAcUiWieldRequirementKind::Heritage;
	default: return EAcUiWieldRequirementKind::Unknown;
	}
}

static EAcUiAppraisalRatingKind AcRatingKindOf(int32 Index)
{
	switch (Index)
	{
	case AC_ITEM_DETAIL_RATING_DAMAGE: return EAcUiAppraisalRatingKind::Damage;
	case AC_ITEM_DETAIL_RATING_DAMAGE_RESIST: return EAcUiAppraisalRatingKind::DamageResist;
	case AC_ITEM_DETAIL_RATING_CRIT: return EAcUiAppraisalRatingKind::Crit;
	case AC_ITEM_DETAIL_RATING_CRIT_RESIST: return EAcUiAppraisalRatingKind::CritResist;
	case AC_ITEM_DETAIL_RATING_CRIT_DAMAGE: return EAcUiAppraisalRatingKind::CritDamage;
	case AC_ITEM_DETAIL_RATING_CRIT_DAMAGE_RESIST: return EAcUiAppraisalRatingKind::CritDamageResist;
	case AC_ITEM_DETAIL_RATING_HEAL_BOOST: return EAcUiAppraisalRatingKind::HealBoost;
	case AC_ITEM_DETAIL_RATING_NETHER_RESIST: return EAcUiAppraisalRatingKind::NetherResist;
	case AC_ITEM_DETAIL_RATING_LIFE_RESIST: return EAcUiAppraisalRatingKind::LifeResist;
	case AC_ITEM_DETAIL_RATING_VITALITY: return EAcUiAppraisalRatingKind::Vitality;
	case AC_ITEM_DETAIL_RATING_PK_DAMAGE: return EAcUiAppraisalRatingKind::PkDamage;
	case AC_ITEM_DETAIL_RATING_PK_DAMAGE_RESIST: return EAcUiAppraisalRatingKind::PkDamageResist;
	case AC_ITEM_DETAIL_RATING_OVERPOWER: return EAcUiAppraisalRatingKind::Overpower;
	case AC_ITEM_DETAIL_RATING_OVERPOWER_REDUCTION: return EAcUiAppraisalRatingKind::OverpowerReduction;
	default: return EAcUiAppraisalRatingKind::Damage;
	}
}

static FString AcResolveSkillName(const UAcCharacterModel* Character, int32 SkillId, const FString& Fallback)
{
	if (!Fallback.IsEmpty())
	{
		return Fallback;
	}
	if (Character && Character->IsValid() && SkillId > 0)
	{
		FAcCharacterSkillValue Skill;
		if (Character->FindSkill(SkillId, Skill) && !Skill.Name.IsEmpty())
		{
			return Skill.Name;
		}
	}
	return FString();
}

static FString AcResolveRequirementName(const UAcCharacterModel* Character, const FAcItemExamine& Examine,
	int32 RawKind, int32 StatId, int32 Difficulty, int32 SlotIndex)
{
	switch (RawKind)
	{
	case 1:
	case 2:
	case 8:
		return AcResolveSkillName(Character, StatId, FString());
	case 3:
	case 4:
		return AcItemTooltipText::AttributeName(StatId).ToString();
	case 5:
	case 6:
		return AcItemTooltipText::VitalName(StatId).ToString();
	case 9:
	case 10:
	case 11:
		if (SlotIndex >= 0 && SlotIndex < 4 && Examine.Has(AC_ITEM_EXAMINE_REQUIREMENT_1 << SlotIndex))
		{
			return Examine.RequirementNames[SlotIndex];
		}
		return RawKind == 11 ? AcItemTooltipText::CreatureTypeName(Difficulty).ToString() : FString();
	case 12:
		return AcItemTooltipText::HeritageName(StatId).ToString();
	default:
		return FString();
	}
}

static void AcPopulateCreatureResult(const FAcUiAppraisal& Appraisal, FAcUiAppraisalCreature& Out)
{
	Out.bKnown = Appraisal.bHasCreature;
	Out.bCharacter = Appraisal.bCharacter;
	Out.bLevelKnown = Appraisal.bHasLevel;
	Out.Level = Appraisal.Level;
	if (Appraisal.bHasCreature)
	{
		Out.Health = Appraisal.CreatureHealth;
		Out.HealthMax = Appraisal.CreatureHealthMax;
	}
	Out.bAttributesKnown = Appraisal.bHasCreatureAttributes;
	if (Appraisal.bHasCreatureAttributes)
	{
		Out.Stamina = Appraisal.CreatureStamina;
		Out.StaminaMax = Appraisal.CreatureStaminaMax;
		Out.Mana = Appraisal.CreatureMana;
		Out.ManaMax = Appraisal.CreatureManaMax;
		Out.Strength = Appraisal.CreatureStrength;
		Out.Endurance = Appraisal.CreatureEndurance;
		Out.Coordination = Appraisal.CreatureCoordination;
		Out.Quickness = Appraisal.CreatureQuickness;
		Out.Focus = Appraisal.CreatureFocus;
		Out.SelfAttribute = Appraisal.CreatureSelf;
	}
	Out.Examine = Appraisal.Examine;
	Out.bExamineTruncated = Appraisal.bExamineTruncated;
}

static void AcPopulateRawProperties(const AcCore::FAppraisalProfile& Profile, FAcUiAppraisalResult& Out)
{
	Out.bRawPropertiesKnown = true;
	for (const auto& Entry : Profile.Integers.Entries)
	{
		Out.RawIntProperties.Add(static_cast<int32>(Entry.first), Entry.second);
	}
	for (const auto& Entry : Profile.LongIntegers.Entries)
	{
		Out.RawInt64Properties.Add(static_cast<int32>(Entry.first), Entry.second);
	}
	for (const auto& Entry : Profile.WireBooleans.Entries)
	{
		Out.RawBoolProperties.Add(static_cast<int32>(Entry.first), Entry.second != 0);
	}
	for (const auto& Entry : Profile.Floats.Entries)
	{
		if (FMath::IsFinite(Entry.second) && FMath::Abs(Entry.second) <= MAX_flt)
		{
			Out.RawFloatProperties.Add(static_cast<int32>(Entry.first), static_cast<float>(Entry.second));
		}
	}
	for (const auto& Entry : Profile.Strings.Entries)
	{
		Out.RawStringProperties.Add(static_cast<int32>(Entry.first), AcBookCodePage::Decode(Entry.second.Text));
	}
}

static void AcPopulateBaseItemFields(const FAcUiAppraisal& Appraisal, FAcUiAppraisalResult& Out)
{
	Out.Item.bValueKnown = Appraisal.bHasValue;
	Out.Item.Value = Appraisal.Value;
	Out.Item.bBurdenKnown = Appraisal.bHasEncumbrance;
	Out.Item.Burden = Appraisal.Encumbrance;
	Out.Item.bWorkmanshipKnown = Appraisal.bHasWorkmanship;
	Out.Item.Workmanship = Appraisal.Workmanship;

	Out.Armor.bArmorLevelKnown = Appraisal.bHasArmorLevel;
	Out.Armor.ArmorLevel = Appraisal.ArmorLevel;
	if (Appraisal.bHasArmor && Appraisal.ArmorMods.Num() >= 8)
	{
		Out.Armor.bProtectionsKnown = true;
		Out.Armor.Slash = Appraisal.ArmorMods[0];
		Out.Armor.Pierce = Appraisal.ArmorMods[1];
		Out.Armor.Bludgeon = Appraisal.ArmorMods[2];
		Out.Armor.Cold = Appraisal.ArmorMods[3];
		Out.Armor.Fire = Appraisal.ArmorMods[4];
		Out.Armor.Acid = Appraisal.ArmorMods[5];
		Out.Armor.Electric = Appraisal.ArmorMods[6];
		Out.Armor.Nether = Appraisal.ArmorMods[7];
	}

	Out.Weapon.bKnown = Appraisal.bHasWeapon;
	if (Appraisal.bHasWeapon)
	{
		Out.Weapon.DamageType = Appraisal.DamageType;
		Out.Weapon.WeaponSkill = Appraisal.WeaponSkill;
		Out.Weapon.Damage = Appraisal.WeaponDamage;
		Out.Weapon.Speed = Appraisal.WeaponTime;
		Out.Weapon.DamageVariance = Appraisal.DamageVariance;
		Out.Weapon.DamageMod = Appraisal.DamageMod;
		Out.Weapon.OffenseMod = Appraisal.WeaponOffense;
	}
	Out.Weapon.bDefenseKnown = Appraisal.bHasWeaponDefense;
	Out.Weapon.DefenseMod = Appraisal.WeaponDefense;
}

static void AcPopulateItemMagic(const FAcUiInventoryDetail& Detail, const UAcMagicModel* Magic, FAcUiAppraisalMagic& Out)
{
	if (Detail.MagicState == static_cast<int32>(AC_ITEM_DETAIL_KNOWN))
	{
		Out.bSpellsKnown = true;
		Out.bSpellsTruncated = (Detail.Flags & AC_ITEM_DETAIL_FLAG_SPELLS_TRUNCATED) != 0;
		Out.Spells.Reserve(Detail.Spells.Num());
		for (const int64 Listed : Detail.Spells)
		{
			const uint32 Raw = static_cast<uint32>(Listed);
			const bool bEnchantment = (Raw & 0x80000000u) != 0u;
			const int64 CleanSpellId = static_cast<int64>(Raw & 0x7FFFFFFFu);
			FAcUiAppraisalSpell& Spell = Out.Spells.AddDefaulted_GetRef();
			Spell.SpellId = CleanSpellId;
			Spell.bEnchantment = bEnchantment;
			if (Magic)
			{
				if (const FAcMagicSpellValue* Def = Magic->FindSpell(CleanSpellId))
				{
					Spell.Name = Def->Name;
				}
			}
		}
	}
	if (Detail.HasValue(AC_ITEM_DETAIL_VALUE_CURRENT_MANA))
	{
		Out.bManaKnown = true;
		Out.CurrentMana = Detail.Values[AC_ITEM_DETAIL_VALUE_CURRENT_MANA];
	}
	if (Detail.HasValue(AC_ITEM_DETAIL_VALUE_MAXIMUM_MANA))
	{
		Out.bMaxManaKnown = true;
		Out.MaxMana = Detail.Values[AC_ITEM_DETAIL_VALUE_MAXIMUM_MANA];
	}
	if (Detail.HasValue(AC_ITEM_DETAIL_VALUE_SPELLCRAFT))
	{
		Out.bSpellcraftKnown = true;
		Out.Spellcraft = Detail.Values[AC_ITEM_DETAIL_VALUE_SPELLCRAFT];
	}
	if (Detail.HasValue(AC_ITEM_DETAIL_VALUE_MANA_RATE_SECONDS))
	{
		Out.bManaRateKnown = true;
		Out.ManaRateSeconds = Detail.Values[AC_ITEM_DETAIL_VALUE_MANA_RATE_SECONDS];
	}
	if (Detail.HasValue(AC_ITEM_DETAIL_VALUE_ITEM_MANA_COST))
	{
		Out.bManaCostKnown = true;
		Out.ManaCost = Detail.Values[AC_ITEM_DETAIL_VALUE_ITEM_MANA_COST];
	}
}

static void AcPopulateItemRequirements(const FAcUiInventoryDetail& Detail, const UAcCharacterModel* Character,
	FAcUiAppraisalRequirements& Out)
{
	const FAcItemDetailExtras& Extras = Detail.Extras;
	const FAcItemExamine& Examine = Extras.Examine;
	const FAcItemUse& Use = Extras.Use;
	const FAcItemLines& Lines = Extras.Lines;

	if (Detail.RestrictionState == static_cast<int32>(AC_ITEM_DETAIL_KNOWN))
	{
		Out.bKnown = true;
		if (Detail.HasValue(AC_ITEM_DETAIL_VALUE_WIELD_REQUIREMENTS) &&
			Detail.HasValue(AC_ITEM_DETAIL_VALUE_WIELD_DIFFICULTY))
		{
			const int32 RawKind = Detail.Values[AC_ITEM_DETAIL_VALUE_WIELD_REQUIREMENTS];
			const int32 StatId = Detail.HasValue(AC_ITEM_DETAIL_VALUE_WIELD_SKILL_TYPE)
				? Detail.Values[AC_ITEM_DETAIL_VALUE_WIELD_SKILL_TYPE] : 0;
			const int32 Difficulty = Detail.Values[AC_ITEM_DETAIL_VALUE_WIELD_DIFFICULTY];
			FAcUiAppraisalRequirement& Req = Out.Wield.AddDefaulted_GetRef();
			Req.Kind = AcWieldRequirementKindOf(RawKind);
			Req.RawKind = RawKind;
			Req.StatId = StatId;
			Req.Difficulty = Difficulty;
			Req.Name = AcResolveRequirementName(Character, Examine, RawKind, StatId, Difficulty, 0);
		}
		for (int32 Index = 0; Index < 3; ++Index)
		{
			if (!Extras.Has(AC_ITEM_DETAIL_EXTRA_REQUIREMENT_2 << Index))
			{
				continue;
			}
			const FAcItemDetailExtras::FRequirement& Source = Extras.Requirements[Index];
			FAcUiAppraisalRequirement& Req = Out.Wield.AddDefaulted_GetRef();
			Req.Kind = AcWieldRequirementKindOf(Source.Kind);
			Req.RawKind = Source.Kind;
			Req.StatId = Source.SkillType;
			Req.Difficulty = Source.Difficulty;
			Req.Name = AcResolveRequirementName(Character, Examine, Source.Kind, Source.SkillType, Source.Difficulty, Index + 1);
		}
	}
	if (Detail.HasValue(AC_ITEM_DETAIL_VALUE_ARCANE_LORE))
	{
		Out.bArcaneLoreKnown = true;
		Out.ArcaneLore = Detail.Values[AC_ITEM_DETAIL_VALUE_ARCANE_LORE];
	}
	if (Detail.HasValue(AC_ITEM_DETAIL_VALUE_SKILL_LEVEL_LIMIT))
	{
		Out.bActivationSkillKnown = true;
		Out.ActivationSkillLevel = Detail.Values[AC_ITEM_DETAIL_VALUE_SKILL_LEVEL_LIMIT];
		Out.ActivationSkillId = Detail.HasValue(AC_ITEM_DETAIL_VALUE_ACTIVATION_SKILL)
			? Detail.Values[AC_ITEM_DETAIL_VALUE_ACTIVATION_SKILL] : 0;
		Out.ActivationSkillName = AcResolveSkillName(Character, Out.ActivationSkillId, FString());
	}
	if (Use.Has(AC_ITEM_USE_MIN_LEVEL))
	{
		Out.bMinLevelKnown = true;
		Out.MinLevel = Use.MinLevel;
	}
	if (Use.Has(AC_ITEM_USE_MAX_LEVEL))
	{
		Out.bMaxLevelKnown = true;
		Out.MaxLevel = Use.MaxLevel;
	}
	if (Use.Has(AC_ITEM_USE_LEVEL))
	{
		Out.bUseLevelKnown = true;
		Out.UseLevel = Use.UseLevel;
	}
	if (Use.Has(AC_ITEM_USE_SKILL))
	{
		Out.bUseSkillKnown = true;
		Out.UseSkillId = Use.UseSkill;
		Out.UseSkillLevel = Use.UseSkillLevel;
		Out.UseSkillName = AcResolveSkillName(Character, Use.UseSkill, Use.UseSkillName);
	}
	if (Use.Has(AC_ITEM_USE_SPECIALIZED))
	{
		Out.bSpecializedSkillKnown = true;
		Out.SpecializedSkillId = Use.SpecializedSkill;
		Out.SpecializedSkillName = AcResolveSkillName(Character, Use.SpecializedSkill, Use.SpecializedSkillName);
	}
	if (Lines.Has(AC_ITEM_LINES_ALLEGIANCE_RANK))
	{
		Out.bAllegianceRankKnown = true;
		Out.AllegianceRank = Lines.AllegianceRank;
	}
	if (Lines.Has(AC_ITEM_LINES_HERITAGE))
	{
		Out.bHeritageKnown = true;
		Out.HeritageName = Lines.HeritageName;
	}
}

static void AcPopulateItemExtras(const FAcUiInventoryDetail& Detail, FAcUiAppraisalResult& Out)
{
	const FAcItemDetailExtras& Extras = Detail.Extras;
	const FAcItemExamine& Examine = Extras.Examine;
	const FAcItemUse& Use = Extras.Use;
	const FAcItemLines& Lines = Extras.Lines;

	if (Detail.HasValue(AC_ITEM_DETAIL_VALUE_MATERIAL_TYPE))
	{
		Out.Item.bMaterialKnown = true;
		Out.Item.MaterialId = Detail.Values[AC_ITEM_DETAIL_VALUE_MATERIAL_TYPE];
		Out.Item.MaterialName = AcItemTooltipText::MaterialName(Out.Item.MaterialId).ToString();
	}
	if (Detail.HasValue(AC_ITEM_DETAIL_VALUE_TINKER_COUNT))
	{
		Out.Item.bTinkersKnown = true;
		Out.Item.TinkerCount = Detail.Values[AC_ITEM_DETAIL_VALUE_TINKER_COUNT];
	}
	if (Use.Has(AC_ITEM_USE_UNLIMITED))
	{
		Out.Item.bUsesKnown = true;
		Out.Item.bUnlimitedUses = true;
		Out.Item.UsesRemaining = 0;
	}
	else if (Use.Has(AC_ITEM_USE_STRUCTURE))
	{
		Out.Item.bUsesKnown = true;
		Out.Item.bUnlimitedUses = false;
		Out.Item.UsesRemaining = Use.Structure;
	}
	if (Detail.HasValue(AC_ITEM_DETAIL_VALUE_EQUIPMENT_SET))
	{
		Out.Item.bEquipmentSetKnown = true;
		Out.Item.EquipmentSetId = Detail.Values[AC_ITEM_DETAIL_VALUE_EQUIPMENT_SET];
		Out.Item.EquipmentSetName = AcItemTooltipText::SetName(Out.Item.EquipmentSetId).ToString();
	}
	if (Extras.Has(AC_ITEM_DETAIL_EXTRA_READ))
	{
		Out.Item.bRatingsKnown = true;
		for (int32 Index = 0; Index < static_cast<int32>(AC_ITEM_DETAIL_RATING_COUNT); ++Index)
		{
			if (Extras.HasRating(Index))
			{
				FAcUiAppraisalRating& Rating = Out.Item.Ratings.AddDefaulted_GetRef();
				Rating.Kind = AcRatingKindOf(Index);
				Rating.Value = Extras.Ratings[Index];
			}
		}
		Out.Item.bPropertiesKnown = true;
		Out.Item.bCannotBeSold = Extras.HasItemFlag(AC_ITEM_DETAIL_ITEM_CANNOT_BE_SOLD);
		Out.Item.bRetained = Extras.HasItemFlag(AC_ITEM_DETAIL_ITEM_RETAINED);
		Out.Item.bDyeable = Extras.HasItemFlag(AC_ITEM_DETAIL_ITEM_DYEABLE);
		Out.Item.bIvoryable = Extras.HasItemFlag(AC_ITEM_DETAIL_ITEM_IVORYABLE);
		Out.Item.bUnenchantable = Extras.HasItemFlag(AC_ITEM_DETAIL_ITEM_UNENCHANTABLE);
	}
	if (Extras.Has(AC_ITEM_DETAIL_EXTRA_IMBUED_EFFECTS))
	{
		Out.Item.bImbuesKnown = true;
		Out.Item.ImbuedEffects = static_cast<int64>(Extras.ImbuedEffects);
		Out.Item.ImbueDescription = AcItemTooltipText::ImbueWords(Extras.ImbuedEffects).ToString();
	}
	if (Extras.Has(AC_ITEM_DETAIL_EXTRA_ITEM_LEVEL))
	{
		Out.Item.bItemLevelKnown = true;
		Out.Item.ItemLevel = Extras.ItemLevel;
		Out.Item.ItemMaxLevel = Extras.ItemMaxLevel;
	}
	if (Extras.Has(AC_ITEM_DETAIL_EXTRA_RARE_ID))
	{
		Out.Item.bRareKnown = true;
		Out.Item.RareId = Extras.RareId;
	}
	if (Extras.Has(AC_ITEM_DETAIL_EXTRA_BONDED))
	{
		Out.Item.bBondedKnown = true;
		Out.Item.Bonded = Extras.Bonded;
	}
	if (Extras.Has(AC_ITEM_DETAIL_EXTRA_ATTUNED))
	{
		Out.Item.bAttunedKnown = true;
		Out.Item.Attuned = Extras.Attuned;
	}
	if (Lines.Has(AC_ITEM_LINES_SALVAGED))
	{
		Out.Item.bSalvagedCountKnown = true;
		Out.Item.SalvagedCount = Lines.SalvagedCount;
	}
	if (Lines.Has(AC_ITEM_LINES_EQUIP))
	{
		Out.Item.bEquipLocationsKnown = true;
		Out.Item.EquipLocations = static_cast<int64>(Lines.ValidLocations);
		Out.Weapon.bAmmoTypeKnown = true;
		Out.Weapon.AmmoType = Lines.AmmoType;
	}
	if (Lines.WeaponType != 0)
	{
		Out.Weapon.bWeaponTypeKnown = true;
		Out.Weapon.WeaponType = Lines.WeaponType;
	}
	if (Lines.Has(AC_ITEM_LINES_RANGE))
	{
		Out.Weapon.bMaxRangeKnown = true;
		Out.Weapon.MaxRangeYards = AcItemTooltipText::MissileRangeYards(Lines.MaxVelocity);
	}
	if (Lines.Has(AC_ITEM_LINES_ELEMENTAL_BONUS))
	{
		Out.Weapon.bElementalDamageBonusKnown = true;
		Out.Weapon.ElementalDamageBonus = Lines.ElementalDamageBonus;
	}
	if (Extras.Has(AC_ITEM_DETAIL_EXTRA_MISSILE_DEFENSE))
	{
		Out.Weapon.bMissileDefenseKnown = true;
		Out.Weapon.MissileDefenseMod = Extras.MissileDefense;
	}
	if (Extras.Has(AC_ITEM_DETAIL_EXTRA_MAGIC_DEFENSE))
	{
		Out.Weapon.bMagicDefenseKnown = true;
		Out.Weapon.MagicDefenseMod = Extras.MagicDefense;
	}
	if (Extras.Has(AC_ITEM_DETAIL_EXTRA_MANA_CONVERSION))
	{
		Out.Weapon.bManaConversionKnown = true;
		Out.Weapon.ManaConversionMod = Extras.ManaConversion;
	}
	if (Extras.Has(AC_ITEM_DETAIL_EXTRA_ELEMENTAL_DAMAGE))
	{
		Out.Weapon.bElementalDamageKnown = true;
		Out.Weapon.ElementalDamageMod = Extras.ElementalDamage;
	}
	if (Extras.Has(AC_ITEM_DETAIL_EXTRA_CASTER_DAMAGE_TYPE))
	{
		Out.Weapon.bCasterDamageTypeKnown = true;
		Out.Weapon.CasterDamageType = Extras.CasterDamageType;
	}
	if (Extras.ShieldAppraisal.IsSet() && Extras.ShieldAppraisal->Level.IsSet())
	{
		Out.Armor.bArmorLevelKnown = true;
		Out.Armor.ArmorLevel = Extras.ShieldAppraisal->Level.GetValue();
	}
	if (Examine.Has(AC_ITEM_EXAMINE_SLAYER))
	{
		Out.Item.bSlayerKnown = true;
		Out.Item.Slayer = Examine.Slayer;
	}
	if (Detail.TextState == static_cast<int32>(AC_ITEM_DETAIL_KNOWN))
	{
		Out.Item.bInscriptionKnown = true;
		Out.Item.Inscription = Detail.Text;
		Out.Item.ScribeName = Extras.Inscription.ScribeName;
	}
	if (Examine.Has(AC_ITEM_EXAMINE_DESCRIPTION))
	{
		Out.Item.bDescriptionKnown = true;
		Out.Item.Description = Examine.Description;
	}
}

FAcUiAppraisalResult UAcUiAppraisals::BuildResult(const FAcUiAppraisal& Appraisal) const
{
	FAcUiAppraisalResult Result;
	Result.Iid = Appraisal.Iid;
	Result.Status = Appraisal.bSuccess ? EAcUiAppraisalStatus::Succeeded : EAcUiAppraisalStatus::Failed;
	Result.bNameKnown = Appraisal.bHasName;
	Result.Name = Appraisal.Name;
	Result.bItemTypeKnown = Appraisal.bHasItemType;
	Result.ItemType = Appraisal.ItemType;

	AcPopulateCreatureResult(Appraisal, Result.Creature);

	TSharedPtr<const FAcNativeAppraisal, ESPMode::ThreadSafe> NativeAppraisal;
	if (AcIsValidAppraisalResultId(Appraisal.Iid))
	{
		const uint32 ObjectId = static_cast<uint32>(Appraisal.Iid);
		if (TestTransport && TestTransport->FindNativeAppraisal)
		{
			NativeAppraisal = TestTransport->FindNativeAppraisal(ObjectId);
		}
		else if (const UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr)
		{
			if (Lobby->IsNativeBackend())
			{
				NativeAppraisal = Lobby->FindNativeAppraisal(ObjectId);
			}
		}
	}
	if (NativeAppraisal)
	{
		AcPopulateRawProperties(NativeAppraisal->Profile, Result);
	}

	if (!Appraisal.bSuccess)
	{
		return Result;
	}
	AcPopulateBaseItemFields(Appraisal, Result);
	if (Appraisal.bHasCreature)
	{
		return Result;
	}

	FAcUiInventoryDetail ProjectedDetail;
	const FAcUiInventoryDetail* Detail = Inventory ? Inventory->FindItemDetail(Appraisal.Iid) : nullptr;
	if (!Detail && NativeAppraisal && !NativeAppraisal->IsCreature())
	{
		const UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
		const AcCore::FClientRuleProfile& Rules = Lobby && Lobby->IsNativeBackend()
			? Lobby->GetNativeClientRules() : AcCore::RetailClientRules;
		const FAcItemDetailRecordState Record = AcProjectNativeItemDetail(*NativeAppraisal, 0u, Rules);
		ProjectedDetail.Iid = Appraisal.Iid;
		ProjectedDetail.MagicState = static_cast<int32>(Record.MagicState);
		ProjectedDetail.RestrictionState = static_cast<int32>(Record.RestrictionState);
		ProjectedDetail.TextState = static_cast<int32>(Record.TextState);
		ProjectedDetail.Flags = static_cast<int32>(Record.Flags);
		ProjectedDetail.ValuePresentMask = static_cast<int32>(Record.ValuePresentMask);
		ProjectedDetail.Values = Record.Values;
		ProjectedDetail.Spells.Reserve(Record.Spells.Num());
		for (const uint32 Spell : Record.Spells)
		{
			ProjectedDetail.Spells.Add(static_cast<int64>(Spell));
		}
		ProjectedDetail.Text = Record.Text;
		ProjectedDetail.Extras = Record.Extras;
		Detail = &ProjectedDetail;
	}
	if (!Detail)
	{
		return Result;
	}

	AcPopulateItemMagic(*Detail, Magic, Result.Magic);
	AcPopulateItemRequirements(*Detail, Character, Result.Requirements);
	AcPopulateItemExtras(*Detail, Result);
	if (!Result.Weapon.bWeaponTypeKnown && Result.bRawPropertiesKnown)
	{
		if (const int32* RawWeaponType = Result.RawIntProperties.Find(353))
		{
			Result.Weapon.bWeaponTypeKnown = true;
			Result.Weapon.WeaponType = *RawWeaponType;
		}
	}
	return Result;
}
