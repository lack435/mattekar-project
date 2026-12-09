#include "AcNativeItemDetailProjection.h"

#include "AcItemTooltipText.h"
#include "AcNativeInscriptionProjection.h"
#include "AcNativeUiEvent.h"
#include "Containers/StringConv.h"
#include "Math/UnrealMathUtility.h"

template<typename ValueType>
static const ValueType* FindNativeItemProperty(const AcCore::FPackableTable<ValueType>& Table, uint32 Key)
{
	const auto Property = Table.Entries.find(Key);
	return Property == Table.Entries.end() ? nullptr : &Property->second;
}

static bool IsNativeItemPropertySet(const AcCore::FAppraisalProfile& Profile, uint32 Key)
{
	const int32* Value = FindNativeItemProperty(Profile.WireBooleans, Key);
	return Value && *Value != 0;
}

static void CopyNativeItemInteger(const AcCore::FAppraisalProfile& Profile, uint32 Key,
	uint32 Bit, int32& OutValue, uint32& OutPresent)
{
	if (const int32* Value = FindNativeItemProperty(Profile.Integers, Key))
	{
		OutValue = *Value;
		OutPresent |= Bit;
	}
}

static void CopyPositiveNativeItemInteger(const AcCore::FAppraisalProfile& Profile, uint32 Key,
	uint32 Bit, int32& OutValue, uint32& OutPresent)
{
	if (const int32* Value = FindNativeItemProperty(Profile.Integers, Key); Value && *Value > 0)
	{
		OutValue = *Value;
		OutPresent |= Bit;
	}
}

static void CopyNativeItemPercent(const AcCore::FAppraisalProfile& Profile, uint32 Key,
	uint32 Bit, int32& OutValue, uint32& OutPresent)
{
	if (const double* Value = FindNativeItemProperty(Profile.Floats, Key); Value && FMath::IsFinite(*Value))
	{
		OutValue = static_cast<int32>(FMath::Clamp(*Value * 100.0, static_cast<double>(MIN_int32), static_cast<double>(MAX_int32)));
		OutPresent |= Bit;
	}
}

static void CopyNativeItemFloat(const AcCore::FAppraisalProfile& Profile, uint32 Key,
	uint32 Bit, float& OutValue, uint32& OutPresent)
{
	if (const double* Value = FindNativeItemProperty(Profile.Floats, Key);
		Value && FMath::IsFinite(*Value) && FMath::Abs(*Value) <= MAX_flt)
	{
		OutValue = static_cast<float>(*Value);
		OutPresent |= Bit;
	}
}

static void CopyNativeItemText(const AcCore::FAppraisalProfile& Profile, uint32 Key, uint32 Bit,
	size_t Capacity, FString& OutText, uint32& OutPresent, uint32& OutTruncated)
{
	if (const AcCore::FPackedName* Property = FindNativeItemProperty(Profile.Strings, Key))
	{
		const size_t Length = FMath::Min(Property->Text.size(), Capacity - 1);
		OutText = AcBookCodePage::Decode(Property->Text.data(), static_cast<int32>(Length));
		OutPresent |= Bit;
		if (Length < Property->Text.size())
		{
			OutTruncated |= Bit;
		}
	}
}

static void ProjectNativeItemValues(const AcCore::FAppraisalProfile& Profile, FAcItemDetailRecordState& Out)
{
	static constexpr struct
	{
		uint32 Key;
		AcItemDetailValueSlot Slot;
	} Properties[] = {
		{158, AC_ITEM_DETAIL_VALUE_WIELD_REQUIREMENTS},
		{159, AC_ITEM_DETAIL_VALUE_WIELD_SKILL_TYPE},
		{160, AC_ITEM_DETAIL_VALUE_WIELD_DIFFICULTY},
		{107, AC_ITEM_DETAIL_VALUE_CURRENT_MANA},
		{108, AC_ITEM_DETAIL_VALUE_MAXIMUM_MANA},
		{106, AC_ITEM_DETAIL_VALUE_SPELLCRAFT},
		{109, AC_ITEM_DETAIL_VALUE_ARCANE_LORE},
		{115, AC_ITEM_DETAIL_VALUE_SKILL_LEVEL_LIMIT},
		{131, AC_ITEM_DETAIL_VALUE_MATERIAL_TYPE},
		{177, AC_ITEM_DETAIL_VALUE_GEM_COUNT},
		{178, AC_ITEM_DETAIL_VALUE_GEM_TYPE},
		{171, AC_ITEM_DETAIL_VALUE_TINKER_COUNT},
		{176, AC_ITEM_DETAIL_VALUE_ACTIVATION_SKILL},
		{265, AC_ITEM_DETAIL_VALUE_EQUIPMENT_SET},
		{117, AC_ITEM_DETAIL_VALUE_ITEM_MANA_COST},
	};
	Out.Values.SetNumZeroed(AC_ITEM_DETAIL_VALUE_COUNT);
	for (const auto& Property : Properties)
	{
		CopyNativeItemInteger(Profile, Property.Key, 1u << Property.Slot,
			Out.Values[Property.Slot], Out.ValuePresentMask);
	}
	if (const double* Rate = FindNativeItemProperty(Profile.Floats, 5); Rate && FMath::IsFinite(*Rate) && *Rate != 0)
	{
		const double RoundedSeconds = FMath::Abs(1.0 / *Rate) + 0.5;
		if (RoundedSeconds <= MAX_int32)
		{
			Out.Values[AC_ITEM_DETAIL_VALUE_MANA_RATE_SECONDS] = static_cast<int32>(RoundedSeconds);
			Out.ValuePresentMask |= 1u << AC_ITEM_DETAIL_VALUE_MANA_RATE_SECONDS;
		}
	}
	Out.MagicState = AC_ITEM_DETAIL_KNOWN;
	Out.RestrictionState = AC_ITEM_DETAIL_KNOWN;
	const size_t SpellCount = FMath::Min(Profile.Spells.size(), size_t{AC_ITEM_DETAIL_MAX_SPELLS});
	Out.Spells.Append(Profile.Spells.data(), static_cast<int32>(SpellCount));
	if (SpellCount < Profile.Spells.size())
	{
		Out.Flags |= AC_ITEM_DETAIL_FLAG_SPELLS_TRUNCATED;
	}
	Out.EnchantState = AC_ITEM_DETAIL_KNOWN;
	Out.ArmorEnchantBits = Profile.ArmorEnchantmentBits;
	Out.WeaponEnchantBits = Profile.WeaponEnchantmentBits;
	Out.ResistEnchantBits = Profile.ResistanceEnchantmentBits;
}

static void ProjectNativeItemUseRequirements(const AcCore::FAppraisalProfile& Profile, FAcItemUse& Out)
{
	CopyPositiveNativeItemInteger(Profile, 86, AC_ITEM_USE_MIN_LEVEL, Out.MinLevel, Out.Present);
	CopyPositiveNativeItemInteger(Profile, 87, AC_ITEM_USE_MAX_LEVEL, Out.MaxLevel, Out.Present);
	CopyPositiveNativeItemInteger(Profile, 369, AC_ITEM_USE_LEVEL, Out.UseLevel, Out.Present);
	const int32* Skill = FindNativeItemProperty(Profile.Integers, 366);
	const int32* Level = FindNativeItemProperty(Profile.Integers, 367);
	if (Skill && *Skill != 0 && Level && *Level != 0)
	{
		Out.Present |= AC_ITEM_USE_SKILL;
		Out.UseSkill = *Skill;
		Out.UseSkillLevel = *Level;
	}
	if (const int32* Specialized = FindNativeItemProperty(Profile.Integers, 368); Specialized && *Specialized != 0)
	{
		Out.Present |= AC_ITEM_USE_SPECIALIZED;
		Out.SpecializedSkill = *Specialized;
	}
}

static void ProjectNativeItemUse(const FAcNativeAppraisal& Appraisal, FAcItemUse& Out)
{
	const AcCore::FAppraisalProfile& Profile = Appraisal.Profile;
	constexpr uint32 HealerDescriptionFlag = 0x10000u;
	constexpr uint32 LockpickDescriptionFlag = 0x20000u;
	constexpr uint32 HealerHookFlag = 0x2u;
	constexpr uint32 LockpickHookFlag = 0x8u;
	const uint32 HookFlags = Profile.Hook ? Profile.Hook->Flags : 0u;
	const bool bHealer = (Appraisal.DescriptionFlags & HealerDescriptionFlag) || (HookFlags & HealerHookFlag);
	if (IsNativeItemPropertySet(Profile, 63))
	{
		Out.Present |= AC_ITEM_USE_UNLIMITED;
	}
	else
	{
		CopyNativeItemInteger(Profile, 92, AC_ITEM_USE_STRUCTURE, Out.Structure, Out.Present);
	}
	if (!Profile.WireSuccess)
	{
		const bool bLockpick = (Appraisal.DescriptionFlags & LockpickDescriptionFlag) || (HookFlags & LockpickHookFlag);
		if ((bHealer || bLockpick) && !Out.Has(AC_ITEM_USE_UNLIMITED | AC_ITEM_USE_STRUCTURE))
		{
			Out.Present |= AC_ITEM_USE_UNKNOWN_USES;
		}
		return;
	}

	Out.Present |= AC_ITEM_USE_READ;
	ProjectNativeItemUseRequirements(Profile, Out);
	CopyNativeItemText(Profile, 14, AC_ITEM_USE_TEXT, AC_ITEM_USE_TEXT_MAX,
		Out.UseText, Out.Present, Out.Truncated);
	CopyNativeItemText(Profile, 38, AC_ITEM_USE_DESTINATION, AC_ITEM_USE_NAME_MAX,
		Out.Destination, Out.Present, Out.Truncated);
	const int32* Vital = FindNativeItemProperty(Profile.Integers, 89);
	const int32* Boost = FindNativeItemProperty(Profile.Integers, 90);
	if (bHealer)
	{
		CopyNativeItemInteger(Profile, 90, AC_ITEM_USE_HEALING_BONUS, Out.BoostValue, Out.Present);
		CopyNativeItemPercent(Profile, 100, AC_ITEM_USE_RESTORATION, Out.RestorationPercent, Out.Present);
	}
	else if (Vital && Boost && (*Vital == 2 || *Vital == 4 || *Vital == 6))
	{
		Out.Present |= AC_ITEM_USE_BOOST;
		Out.BoosterVital = *Vital;
		Out.BoostValue = *Boost;
	}
	if (!Profile.Hook && (Appraisal.ItemCapacity > 0 || Appraisal.ContainerCapacity > 0))
	{
		Out.Present |= AC_ITEM_USE_CAPACITY;
		Out.ItemsCapacity = Appraisal.ItemCapacity;
		Out.ContainersCapacity = Appraisal.ContainerCapacity;
	}
	const int32* Pages = FindNativeItemProperty(Profile.Integers, 174);
	const int32* MaximumPages = FindNativeItemProperty(Profile.Integers, 175);
	if (Pages && MaximumPages)
	{
		Out.Present |= AC_ITEM_USE_PAGES;
		Out.PagesUsed = *Pages;
		Out.PagesMax = *MaximumPages;
	}
	if (const int32* Locked = FindNativeItemProperty(Profile.WireBooleans, 3))
	{
		Out.Present |= AC_ITEM_USE_LOCK;
		Out.Locked = *Locked != 0;
	}
	CopyNativeItemInteger(Profile, 38, AC_ITEM_USE_LOCK_RESISTANCE, Out.LockResistance, Out.Present);
	CopyNativeItemInteger(Profile, 173, AC_ITEM_USE_LOCKPICK_CHANCE, Out.LockpickChance, Out.Present);
	constexpr uint32 SpellListMask = 0x10u;
	if ((Profile.WireMask & SpellListMask) == 0)
	{
		CopyNativeItemInteger(Profile, 107, AC_ITEM_USE_STORED_MANA, Out.StoredMana, Out.Present);
		CopyNativeItemPercent(Profile, 87, AC_ITEM_USE_EFFICIENCY, Out.EfficiencyPercent, Out.Present);
		CopyNativeItemPercent(Profile, 137, AC_ITEM_USE_DESTROY_CHANCE, Out.DestroyPercent, Out.Present);
	}
	CopyNativeItemInteger(Profile, 193, AC_ITEM_USE_KEYS, Out.Keys, Out.Present);
	constexpr uint32 PortalItemType = 0x10000u;
	if (const int32* PortalMask = FindNativeItemProperty(Profile.Integers, 111);
		PortalMask && (Appraisal.ItemType.Get(0u) & PortalItemType) != 0)
	{
		Out.Present |= AC_ITEM_USE_PORTAL;
		Out.PortalBitmask = static_cast<uint32>(*PortalMask);
	}
	if (FindNativeItemProperty(Profile.Integers, 267) && FindNativeItemProperty(Profile.Integers, 98))
	{
		CopyNativeItemInteger(Profile, 268, AC_ITEM_USE_LIFESPAN, Out.RemainingLifespan, Out.Present);
	}
	if (!IsNativeItemPropertySet(Profile, 85) && !IsNativeItemPropertySet(Profile, 94))
	{
		CopyNativeItemText(Profile, 25, AC_ITEM_USE_CRAFTSMAN, AC_ITEM_USE_NAME_MAX,
			Out.Craftsman, Out.Present, Out.Truncated);
	}
}

static void ProjectNativeItemActivationRequirements(const AcCore::FAppraisalProfile& Profile, FAcItemLines& Out)
{
	CopyPositiveNativeItemInteger(Profile, 110, AC_ITEM_LINES_ALLEGIANCE_RANK, Out.AllegianceRank, Out.Present);
	if (const int32* Heritage = FindNativeItemProperty(Profile.Integers, 188); Heritage && *Heritage != 0)
	{
		Out.HeritageName = AcItemTooltipText::HeritageName(*Heritage).ToString();
		if (!Out.HeritageName.IsEmpty())
		{
			Out.Present |= AC_ITEM_LINES_HERITAGE;
		}
	}
	const int32* Attribute = FindNativeItemProperty(Profile.Integers, 257);
	const int32* AttributeLevel = FindNativeItemProperty(Profile.Integers, 258);
	if (Attribute && AttributeLevel && *AttributeLevel > 0)
	{
		Out.AttributeName = AcItemTooltipText::AttributeName(*Attribute).ToString();
		if (!Out.AttributeName.IsEmpty())
		{
			Out.Present |= AC_ITEM_LINES_ATTRIBUTE;
			Out.AttributeLevel = *AttributeLevel;
		}
	}
	const int32* Vital = FindNativeItemProperty(Profile.Integers, 259);
	const int32* VitalLevel = FindNativeItemProperty(Profile.Integers, 260);
	if (Vital && VitalLevel && *VitalLevel > 0)
	{
		Out.VitalName = AcItemTooltipText::VitalName(*Vital).ToString();
		if (!Out.VitalName.IsEmpty())
		{
			Out.Present |= AC_ITEM_LINES_VITAL;
			Out.VitalLevel = *VitalLevel;
		}
	}
	if (IsNativeItemPropertySet(Profile, 85))
	{
		Out.Present |= AC_ITEM_LINES_ALLOWED_WIELDER;
	}
	if (IsNativeItemPropertySet(Profile, 94))
	{
		Out.Present |= AC_ITEM_LINES_ALLOWED_ACTIVATOR;
	}
	if (Out.Has(AC_ITEM_LINES_ALLOWED_WIELDER | AC_ITEM_LINES_ALLOWED_ACTIVATOR))
	{
		uint32 Truncated = 0;
		CopyNativeItemText(Profile, 25, AC_ITEM_LINES_ALLOWED_NAME, AC_ITEM_LINES_NAME_MAX,
			Out.AllowedName, Out.Present, Truncated);
	}
}

static void ProjectNativeItemLines(const FAcNativeAppraisal& Appraisal, FAcItemLines& Out)
{
	const AcCore::FAppraisalProfile& Profile = Appraisal.Profile;
	Out.Present = AC_ITEM_LINES_READ;
	if (Profile.Hook || Appraisal.ItemType.IsSet())
	{
		Out.Present |= AC_ITEM_LINES_EQUIP;
		Out.ValidLocations = Profile.Hook ? Profile.Hook->ValidLocations : Appraisal.ValidLocations;
		Out.AmmoType = Profile.Hook ? static_cast<int32>(Profile.Hook->AmmoType) : Appraisal.AmmoType;
	}
	constexpr uint32 ArmourOrClothing = 0x6u;
	if (!Profile.Hook && (Appraisal.ItemType.Get(0u) & ArmourOrClothing) != 0)
	{
		Out.ClothingPriority = Appraisal.ClothingPriority;
	}
	constexpr uint32 WeaponTypeProperty = 353;
	if (const int32* WeaponType = FindNativeItemProperty(Profile.Integers, WeaponTypeProperty))
	{
		Out.WeaponType = *WeaponType;
	}
	constexpr uint32 MissileWeaponLocation = 0x400000u;
	if ((Out.ValidLocations & MissileWeaponLocation) && Profile.Weapon &&
		FMath::IsFinite(Profile.Weapon->MaxVelocity) && Profile.Weapon->MaxVelocity > 0)
	{
		Out.Present |= AC_ITEM_LINES_RANGE;
		Out.MaxVelocity = Profile.Weapon->MaxVelocity;
		Out.bVelocityEstimated = Profile.Weapon->MaxVelocityEstimated != 0;
	}
	if (const int32* Bonus = FindNativeItemProperty(Profile.Integers, 204); Bonus && *Bonus > 0)
	{
		Out.Present |= AC_ITEM_LINES_ELEMENTAL_BONUS;
		Out.ElementalDamageBonus = *Bonus;
	}
	if (FindNativeItemProperty(Profile.Integers, 105))
	{
		CopyNativeItemInteger(Profile, 170, AC_ITEM_LINES_SALVAGED, Out.SalvagedCount, Out.Present);
	}
	if (const int32* Cloak = FindNativeItemProperty(Profile.Integers, 352); Cloak && *Cloak == 2)
	{
		Out.Present |= AC_ITEM_LINES_CLOAK;
	}
	ProjectNativeItemActivationRequirements(Profile, Out);
}

static void ProjectNativeItemExtras(const AcCore::FAppraisalProfile& Profile, FAcItemDetailExtras& Out)
{
	Out.PresentMask = AC_ITEM_DETAIL_EXTRA_READ;
	CopyNativeItemInteger(Profile, 33, AC_ITEM_DETAIL_EXTRA_BONDED, Out.Bonded, Out.PresentMask);
	CopyNativeItemInteger(Profile, 114, AC_ITEM_DETAIL_EXTRA_ATTUNED, Out.Attuned, Out.PresentMask);
	CopyNativeItemFloat(Profile, 144, AC_ITEM_DETAIL_EXTRA_MANA_CONVERSION, Out.ManaConversion, Out.PresentMask);
	CopyNativeItemFloat(Profile, 149, AC_ITEM_DETAIL_EXTRA_MISSILE_DEFENSE, Out.MissileDefense, Out.PresentMask);
	CopyNativeItemFloat(Profile, 150, AC_ITEM_DETAIL_EXTRA_MAGIC_DEFENSE, Out.MagicDefense, Out.PresentMask);
	CopyNativeItemFloat(Profile, 152, AC_ITEM_DETAIL_EXTRA_ELEMENTAL_DAMAGE, Out.ElementalDamage, Out.PresentMask);
	CopyNativeItemText(Profile, 16, AC_ITEM_EXAMINE_DESCRIPTION, AC_ITEM_EXAMINE_DESCRIPTION_MAX,
		Out.Examine.Description, Out.Examine.Present, Out.Examine.Truncated);
	if (Out.Examine.Description.IsEmpty())
	{
		CopyNativeItemText(Profile, 15, AC_ITEM_EXAMINE_DESCRIPTION, AC_ITEM_EXAMINE_DESCRIPTION_MAX,
			Out.Examine.Description, Out.Examine.Present, Out.Examine.Truncated);
	}
	static constexpr struct
	{
		uint32 Key;
		uint32 Flag;
	} Properties[] = {
		{91, AC_ITEM_DETAIL_ITEM_RETAINED},
		{99, AC_ITEM_DETAIL_ITEM_IVORYABLE},
		{100, AC_ITEM_DETAIL_ITEM_DYEABLE},
		{108, AC_ITEM_DETAIL_ITEM_RARE_TIMER},
	};
	for (const auto& Property : Properties)
	{
		if (IsNativeItemPropertySet(Profile, Property.Key))
		{
			Out.ItemFlags |= Property.Flag;
		}
	}
	if (const int32* Sellable = FindNativeItemProperty(Profile.WireBooleans, 69); Sellable && *Sellable == 0)
	{
		Out.ItemFlags |= AC_ITEM_DETAIL_ITEM_CANNOT_BE_SOLD;
	}
	if (const int32* Difficulty = FindNativeItemProperty(Profile.Integers, 36); Difficulty && *Difficulty >= 9999)
	{
		Out.ItemFlags |= AC_ITEM_DETAIL_ITEM_UNENCHANTABLE;
	}
}

FAcItemDetailRecordState AcProjectNativeItemDetail(const FAcNativeAppraisal& Appraisal, uint32 PlayerEpoch,
	const AcCore::FClientRuleProfile& Rules)
{
	FAcItemDetailRecordState Result = AcProjectNativeInscription(Appraisal.Inscription, PlayerEpoch);
	ProjectNativeItemUse(Appraisal, Result.Extras.Use);
	if (!Appraisal.Profile.WireSuccess)
	{
		return Result;
	}
	ProjectNativeItemValues(Appraisal.Profile, Result);
	ProjectNativeItemLines(Appraisal, Result.Extras.Lines);
	ProjectNativeItemExtras(Appraisal.Profile, Result.Extras);
	constexpr uint32 ShieldLocation = 0x200000u;
	if ((Result.Extras.Lines.ValidLocations & ShieldLocation) != 0 &&
		(Rules.ShieldLevelProperty != AcCore::RetailClientRules.ShieldLevelProperty || !Rules.UnknownShieldText.empty()))
	{
		FAcItemDetailExtras::FShieldAppraisal& Shield = Result.Extras.ShieldAppraisal.Emplace();
		if (const int32* Level = FindNativeItemProperty(Appraisal.Profile.Integers, Rules.ShieldLevelProperty))
		{
			Shield.Level = *Level;
		}
		else if (!Rules.UnknownShieldText.empty())
		{
			const FUTF8ToTCHAR Text(Rules.UnknownShieldText.data(), static_cast<int32>(Rules.UnknownShieldText.size()));
			Shield.UnknownText = FString(Text.Length(), Text.Get());
		}
	}
	return Result;
}
