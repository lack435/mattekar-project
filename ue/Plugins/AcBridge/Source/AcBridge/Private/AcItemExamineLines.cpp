// ADR 0046 P3-14c: the retail examine panel's lines for one item (re/offsets/item-examine-panel.md), moved
// verbatim out of the Inventory's item tooltip so the target frame's Details show the same lines.

#include "AcItemExamineLines.h"

#include "AcCharacterModel.h"
#include "AcInventoryDomain.h"
#include "AcInventoryHelpers.h"
#include "AcItemCooldowns.h"
#include "AcItemTooltipText.h"
#include "AcMagicModel.h"
#include "AcPaperDollPortrait.h"
#include "AcSpellIconArt.h"
#include "AcUiInventoryModel.h"
#include "ac_bridge_protocol.h"

#include "HAL/PlatformTime.h"

#define LOCTEXT_NAMESPACE "MattekarInventory"

namespace AcItemExamineLines
{
	// v164 (#4641): the EquipMask bits retail's weapon block tests, and the Shield skill its effective level reads.
	static constexpr uint32 ShieldLocation = 0x200000u;
	static constexpr uint32 MissileWeaponLocation = 0x400000u;
	static constexpr uint32 MissileAmmoLocation = 0x800000u;
	static constexpr int32 ShieldSkillId = 48;
	// Skill ids the requirements read (retail SKILL enum).
	static constexpr int32 ArcaneLoreSkillId = 14;
	// Wield requirement kinds (STypeInt 158, ACE WieldRequirement).
	enum EWieldRequirement : int32
	{
		WieldSkill = 1,
		WieldBaseSkill = 2,
		WieldAttribute = 3,
		WieldBaseAttribute = 4,
		WieldVital = 5,
		WieldBaseVital = 6,
		WieldLevel = 7,
		WieldTraining = 8,
		// 9-11 (a property, a creature type) are rare and not named yet (#2002).
		WieldHeritage = 12,
	};

	static EAcUiTone EnchantmentTone(const FAcUiInventoryDetail& Detail, EAcComparableStat Stat)
	{
		switch (UAcUiInventoryModel::GetStatEnchantment(Detail, Stat))
		{
		case EAcStatEnchantment::Beneficial: return EAcUiTone::Positive;
		case EAcStatEnchantment::Harmful: return EAcUiTone::Negative;
		default: return EAcUiTone::Normal;
		}
	}

	static bool IsPresent(const FAcUiInventoryDetail& Detail, EAcComparableStat Stat)
	{
		const FAcComparableStatDesc* Desc = UAcUiInventoryModel::GetComparableStatDescriptors().FindByPredicate(
			[Stat](const FAcComparableStatDesc& Candidate) { return Candidate.StatId == Stat; });
		return Desc != nullptr && Desc->Present(Detail);
	}

	static int32 ValueOr(const FAcUiInventoryDetail& Detail, int32 Slot, int32 Fallback)
	{
		return Detail.HasValue(Slot) ? Detail.Values[Slot] : Fallback;
	}

	/** A protection's short label (the Armor block's heading says what they are). */
	FText ProtectionLabel(int32 Index)
	{
		static const FText Labels[] = {
			LOCTEXT("ProtSlashing", "Slashing"), LOCTEXT("ProtPiercing", "Piercing"),
			LOCTEXT("ProtBludgeoning", "Bludgeoning"), LOCTEXT("ProtCold", "Cold"), LOCTEXT("ProtFire", "Fire"),
			LOCTEXT("ProtAcid", "Acid"), LOCTEXT("ProtElectric", "Electric"), LOCTEXT("ProtNether", "Nether"),
		};
		return Index >= 0 && Index < UE_ARRAY_COUNT(Labels) ? Labels[Index] : FText::GetEmpty();
	}

	static FText RetailHarmfulProtection(int32 Index, int32 ArmorLevel, float Modifier)
	{
		static const FText Warnings[] = {
			LOCTEXT("HarmfulSlashing", "Your armor will rend and slash you if hit."),
			LOCTEXT("HarmfulPiercing", "Your armor will cave in and pierce you if hit."),
			LOCTEXT("HarmfulBludgeoning", "Your armor will shatter and bruise you if hit."),
			LOCTEXT("HarmfulCold", "Your armor is unnaturally cold."),
			LOCTEXT("HarmfulFire", "Your armor is flammable."),
			LOCTEXT("HarmfulAcid", "Your armor itches and burns your skin."),
			LOCTEXT("HarmfulElectric", "Your armor is extremely conductive."),
			LOCTEXT("HarmfulNether", "Your armor is infused with shadow."),
		};
		return FText::Format(LOCTEXT("HarmfulProtectionWithArmor", "{0}  ({1})"), Warnings[Index],
			FText::AsCultureInvariant(FString::Printf(TEXT("%.0f"), ArmorLevel * static_cast<double>(Modifier))));
	}

	static FText WeaponSkillText(const FString& Skill, int32 WeaponType)
	{
		static const FText Subtypes[] = {
			LOCTEXT("SubtypeUnarmed", "Unarmed Weapon"), LOCTEXT("SubtypeSword", "Sword"),
			LOCTEXT("SubtypeAxe", "Axe"), LOCTEXT("SubtypeMace", "Mace"), LOCTEXT("SubtypeSpear", "Spear"),
			LOCTEXT("SubtypeDagger", "Dagger"), LOCTEXT("SubtypeStaff", "Staff"), LOCTEXT("SubtypeBow", "Bow"),
			LOCTEXT("SubtypeCrossbow", "Crossbow"), LOCTEXT("SubtypeThrown", "Thrown"),
		};
		const FText Name = FText::FromString(Skill);
		return WeaponType > 0 && WeaponType <= UE_ARRAY_COUNT(Subtypes)
			? FText::Format(LOCTEXT("WeaponSkillWithSubtype", "{0} ({1})"), Name, Subtypes[WeaponType - 1]) : Name;
	}

	static FText StatSentence(const FText& Value, bool bRetailExamination)
	{
		return bRetailExamination ? FText::Format(LOCTEXT("RetailStatSentence", "{0}."), Value) : Value;
	}

	static void AppendWearableCoverage(const FAcItemLines& Lines, FAcUiRichTooltipContent& Out)
	{
		if (!Lines.ClothingPriority.IsSet())
		{
			return;
		}
		// The body has an armor layer and a clothing layer. Head and hands have one equip region each.
		struct FCoverageRegion
		{
			uint32 Locations;
			uint32 Layers;
			FText Name;
		};
		static const FCoverageRegion Regions[] = {
			{AcPaperDollPortrait::HeadRegion, 0, LOCTEXT("CoverageHead", "Head")},
			{AcPaperDollPortrait::ChestRegion, 0x0408u, LOCTEXT("CoverageChest", "Chest")},
			{AcPaperDollPortrait::AbdomenRegion, 0x0810u, LOCTEXT("CoverageAbdomen", "Abdomen")},
			{AcPaperDollPortrait::UpperArmsRegion, 0x1020u, LOCTEXT("CoverageUpperArms", "Upper Arms")},
			{AcPaperDollPortrait::LowerArmsRegion, 0x2040u, LOCTEXT("CoverageLowerArms", "Lower Arms")},
			{AcPaperDollPortrait::HandsRegion, 0, LOCTEXT("CoverageHands", "Hands")},
			{AcPaperDollPortrait::UpperLegsRegion, 0x4002u, LOCTEXT("CoverageUpperLegs", "Upper Legs")},
			{AcPaperDollPortrait::LowerLegsRegion, 0x8004u, LOCTEXT("CoverageLowerLegs", "Lower Legs")},
			{AcPaperDollPortrait::FeetRegion, 0x10000u, LOCTEXT("CoverageFeet", "Feet")},
		};
		const uint32 ClothingPriority = Lines.ClothingPriority.GetValue();
		TArray<FText> Covered;
		for (const FCoverageRegion& Region : Regions)
		{
			if ((Lines.ValidLocations & Region.Locations) && (!Region.Layers || (ClothingPriority & Region.Layers)))
			{
				Covered.Add(Region.Name);
			}
		}
		if (!Covered.IsEmpty())
		{
			Out.AddNote(FText::Format(LOCTEXT("Coverage", "Covers {0}"),
				FText::Join(LOCTEXT("CoverageSeparator", ", "), Covered)));
		}
	}

	TOptional<int32> CurrentValue(const FContext& Context)
	{
		const bool bResident = (Context.Item.MetadataFlags & AC_INVENTORY_META_BURDEN_VALUE) != 0;
		const bool bAppraised = Context.Detail && IsPresent(*Context.Detail, EAcComparableStat::ItemValue);
		if (bAppraised && (!bResident || Context.bRetailExamination))
		{
			return Context.Detail->Value;
		}
		return bResident ? TOptional<int32>(Context.Item.BaseValue) : TOptional<int32>();
	}

	TOptional<int32> CurrentBurden(const FContext& Context)
	{
		const bool bResident = (Context.Item.MetadataFlags & AC_INVENTORY_META_BURDEN_VALUE) != 0;
		const bool bAppraised = Context.Detail && IsPresent(*Context.Detail, EAcComparableStat::Encumbrance);
		const bool bFollowsStack = bResident && Context.Item.MaxStackSize > 1 && !Context.bRetailExamination;
		if (bAppraised && !bFollowsStack)
		{
			return Context.Detail->Encumbrance;
		}
		return bResident ? TOptional<int32>(Context.Item.BaseBurden) : TOptional<int32>();
	}

	/** Value and burden, then coverage and its make: workmanship, material, gems, tinkering. */
	void AppendBasics(const FContext& Context, FAcUiRichTooltipContent& Out)
	{
		const FAcUiInventoryItem& Item = Context.Item;
		const FAcUiInventoryDetail* Detail = Context.Detail;
		const bool bResidentWorkmanship = (Item.MetadataFlags & AC_INVENTORY_META_MATERIAL_WORKMANSHIP) != 0;
		if (const TOptional<int32> Value = CurrentValue(Context))
		{
			Out.AddRow(LOCTEXT("RowValue", "Value"), FText::AsNumber(Value.GetValue()), EAcUiTone::Normal, Context.PyrealIcon);
		}
		if (const TOptional<int32> Burden = CurrentBurden(Context))
		{
			Out.AddRow(LOCTEXT("RowBurden", "Burden"), FText::AsNumber(Burden.GetValue()));
		}
		if (Detail && !Context.bRetailExamination)
		{
			AppendWearableCoverage(Detail->Extras.Lines, Out);
		}
		// A salvage bag's workmanship is an average the inventory holds exactly; the appraisal's is whole.
		double Workmanship = 0.0;
		if (bResidentWorkmanship && !FMath::IsNearlyEqual(Item.Workmanship, FMath::RoundToFloat(Item.Workmanship)))
		{
			Workmanship = Item.Workmanship;
		}
		else if (Detail != nullptr && IsPresent(*Detail, EAcComparableStat::Workmanship))
		{
			Workmanship = Detail->Workmanship;
		}
		else if (bResidentWorkmanship)
		{
			Workmanship = Item.Workmanship;
		}
		// v164 (#4641): a salvage's appraisal gives its whole workmanship and how many items it came from; retail
		// shows their average (ShowTinkeringInfo).
		const FAcItemLines* Lines = Detail != nullptr ? &Detail->Extras.Lines : nullptr;
		const bool bSalvaged = Lines != nullptr && Lines->Has(AC_ITEM_LINES_SALVAGED) && Lines->SalvagedCount > 0 &&
			IsPresent(*Detail, EAcComparableStat::Workmanship);
		if (bSalvaged)
		{
			Workmanship = static_cast<double>(Detail->Workmanship) / static_cast<double>(Lines->SalvagedCount);
		}
		const FText Made = AcItemTooltipText::Workmanship(Workmanship);
		if (!Made.IsEmpty())
		{
			Out.AddRow(LOCTEXT("RowWorkmanship", "Workmanship"), Made);
		}
		if (bSalvaged)
		{
			Out.AddRow(LOCTEXT("RowSalvagedFrom", "Salvaged from"),
				FText::Format(LOCTEXT("SalvagedItems", "{0} {0}|plural(one=item,other=items)"), Lines->SalvagedCount));
		}
		if (Detail == nullptr)
		{
			return;
		}
		const FText Material = AcItemTooltipText::MaterialName(ValueOr(*Detail, AC_ITEM_DETAIL_VALUE_MATERIAL_TYPE, 0));
		if (!Material.IsEmpty())
		{
			Out.AddRow(LOCTEXT("RowMaterial", "Material"), Material);
		}
		const int32 Gems = ValueOr(*Detail, AC_ITEM_DETAIL_VALUE_GEM_COUNT, 0);
		if (Gems > 0)
		{
			const FText GemType = AcItemTooltipText::MaterialName(ValueOr(*Detail, AC_ITEM_DETAIL_VALUE_GEM_TYPE, 0));
			Out.AddRow(LOCTEXT("RowGems", "Gems"), GemType.IsEmpty() ? FText::AsNumber(Gems)
				: FText::Format(LOCTEXT("GemsOfType", "{0} ({1})"), FText::AsNumber(Gems), GemType));
		}
		const int32 Tinkers = ValueOr(*Detail, AC_ITEM_DETAIL_VALUE_TINKER_COUNT, 0);
		if (Tinkers > 0)
		{
			Out.AddRow(LOCTEXT("RowTinkered", "Tinkered"),
				FText::Format(LOCTEXT("TinkeredTimes", "{0} {0}|plural(one=time,other=times)"), Tinkers));
		}
		// v107 (#1915): the panel's Set and Ratings lines follow its tinkering (ShowSet, ShowRatings).
		const FAcItemDetailExtras& Extras = Detail->Extras;
		if (Extras.Examine.Has(AC_ITEM_EXAMINE_TINKER))
		{
			Out.AddNote(FText::Format(LOCTEXT("LastTinkeredBy", "Last tinkered by {0}."),
				FText::FromString(Extras.Examine.LastTinkeredBy)));
		}
		if (Extras.Examine.Has(AC_ITEM_EXAMINE_IMBUER))
		{
			Out.AddNote(FText::Format(LOCTEXT("ImbuedBy", "Imbued by {0}."),
				FText::FromString(Extras.Examine.ImbuedBy)));
		}
		if (Detail->HasValue(AC_ITEM_DETAIL_VALUE_EQUIPMENT_SET))
		{
			const FText Set = AcItemTooltipText::SetName(Detail->Values[AC_ITEM_DETAIL_VALUE_EQUIPMENT_SET]);
			if (!Set.IsEmpty())
			{
				Out.AddRow(LOCTEXT("RowSet", "Set"), Set);
			}
		}
		const FText Ratings = AcItemTooltipText::Ratings(Extras);
		if (!Ratings.IsEmpty())
		{
			Out.AddNote(FText::Format(LOCTEXT("RatingsLine", "Ratings: {0}."), Ratings), EAcUiTone::Normal);
		}
		if (Extras.HasRating(AC_ITEM_DETAIL_RATING_VITALITY) && Extras.Ratings[AC_ITEM_DETAIL_RATING_VITALITY] > 0)
		{
			Out.AddRow(LOCTEXT("RowVitality", "Vitality"), FText::Format(LOCTEXT("VitalityBonus", "+{0}"),
				FText::AsNumber(Extras.Ratings[AC_ITEM_DETAIL_RATING_VITALITY])));
		}
		if (Context.bRetailExamination)
		{
			// Stock starts its weapon and coverage pass on a new paragraph, even when it has no rows.
			Out.AddSeparator();
			AppendWearableCoverage(Extras.Lines, Out);
		}
	}

	/** The panel's weapon lines: skill, damage, modifier, speed, and the two bonuses, each coloured by its enchantment. */
	void AppendWeapon(const FContext& Context, FAcUiRichTooltipContent& Out)
	{
		const FAcUiInventoryDetail& Detail = *Context.Detail;
		const FAcItemLines& Lines = Detail.Extras.Lines;
		const bool bRetail = Context.bRetailExamination;
		const bool bEquip = Lines.Has(AC_ITEM_LINES_EQUIP);
		// v164 (#4641): a shield's lines come first: its base shield level, and that level as the player's Shield skill
		// holds it (half the skill unless specialized, never above the shield's).
		if (bEquip && (Lines.ValidLocations & ShieldLocation) != 0u)
		{
			const TOptional<FAcItemDetailExtras::FShieldAppraisal>& ShieldAppraisal = Detail.Extras.ShieldAppraisal;
			const bool bHasLevel = ShieldAppraisal ? ShieldAppraisal->Level.IsSet() :
				IsPresent(Detail, EAcComparableStat::ArmorLevel);
			if (bHasLevel)
			{
				const int32 ShieldLevel = ShieldAppraisal ? ShieldAppraisal->Level.GetValue() : Detail.ArmorLevel;
				Out.AddRow(bRetail ? LOCTEXT("RetailBaseShieldLevel", "Base Shield Level")
					: LOCTEXT("RowBaseShieldLevel", "Base shield level"), FText::AsNumber(ShieldLevel),
					EnchantmentTone(Detail, EAcComparableStat::ArmorLevel));
				FAcCharacterSkillValue Shield;
				if (Context.Character != nullptr && Context.Character->FindSkill(ShieldSkillId, Shield))
				{
					const int32 Skill = Shield.AdvancementClass == EAcCharacterAdvancementClass::Specialized
						? Shield.EffectiveValue : Shield.EffectiveValue / 2;
					const FText Level = FText::AsNumber(FMath::Min(Skill, ShieldLevel));
					Out.AddRow(bRetail ? LOCTEXT("RetailEffectiveShieldLevel", "Effective Shield Level ")
						: LOCTEXT("RowEffectiveShieldLevel", "Effective shield"), bRetail
						? FText::Format(LOCTEXT("RetailShieldSkill", "{0} (with Shield skill)"), Level) : Level);
				}
			}
			else if (ShieldAppraisal && !ShieldAppraisal->UnknownText.IsEmpty())
			{
				Out.AddNote(FText::FromString(ShieldAppraisal->UnknownText), EAcUiTone::Muted);
			}
			else
			{
				Out.AddRow(bRetail ? LOCTEXT("RetailShieldLevel", "Shield Level") : LOCTEXT("RowShieldLevel", "Shield level"),
					LOCTEXT("ShieldLevelUnknown", "Unknown"), EAcUiTone::Muted);
			}
		}
		if (IsPresent(Detail, EAcComparableStat::WeaponDamage))
		{
			FAcCharacterSkillValue Skill;
			if (Context.Character != nullptr && Detail.WeaponSkill > 0 && Context.Character->FindSkill(Detail.WeaponSkill, Skill) &&
				!Skill.Name.IsEmpty())
			{
				Out.AddRow(LOCTEXT("RowSkill", "Skill"), WeaponSkillText(Skill.Name, bRetail ? Lines.WeaponType : 0));
			}
			// #4641: a launcher's damage adds to its ammunition's. Retail labels it "Damage Bonus" with no damage type,
			// and shows it at 0, for a missile-weapon location with an ammunition type (ShowWeaponAndArmorData 0x4B1972).
			const bool bLauncher = bEquip && (Lines.ValidLocations & MissileWeaponLocation) != 0u && Lines.AmmoType != 0;
			if (bLauncher && Detail.WeaponDamage >= 0)
			{
				EAcUiTone Tone = EnchantmentTone(Detail, EAcComparableStat::WeaponDamage);
				if (Tone == EAcUiTone::Normal)
				{
					Tone = EnchantmentTone(Detail, EAcComparableStat::DamageVariance);
				}
				Out.AddRow(bRetail ? LOCTEXT("RetailDamageBonus", "Damage Bonus") : LOCTEXT("RowDamageBonus", "Damage bonus"),
					AcItemTooltipText::DamageRange(Detail.WeaponDamage, Detail.DamageVariance, bRetail), Tone);
			}
			else if (Detail.WeaponDamage > 0)
			{
				FText Damage = AcItemTooltipText::DamageRange(Detail.WeaponDamage, Detail.DamageVariance, bRetail);
				FString Types = AcInventoryHelpers::DamageTypeLabel(Detail.DamageType).ToString();
				if (!Types.IsEmpty())
				{
					// Mid-sentence, the damage type reads in lower case ("13.5-27, slashing").
					if (!bRetail)
					{
						Types[0] = FChar::ToLower(Types[0]);
					}
					Damage = FText::Format(LOCTEXT("DamageWithType", "{0}, {1}"), Damage, FText::FromString(Types));
				}
				EAcUiTone Tone = EnchantmentTone(Detail, EAcComparableStat::WeaponDamage);
				if (Tone == EAcUiTone::Normal)
				{
					Tone = EnchantmentTone(Detail, EAcComparableStat::DamageVariance);
				}
				Out.AddRow(LOCTEXT("RowDamage", "Damage"), Damage, Tone);
			}
			// v164 (#4641): a weapon's elemental damage bonus (int 204), in its own damage type.
			if (Lines.Has(AC_ITEM_LINES_ELEMENTAL_BONUS))
			{
				FString Types = AcInventoryHelpers::DamageTypeLabel(Detail.DamageType).ToString();
				const FText Amount = FText::AsNumber(Lines.ElementalDamageBonus);
				FText Bonus = bRetail ? Amount : FText::Format(LOCTEXT("PlusValue", "+{0}"), Amount);
				if (!Types.IsEmpty())
				{
					if (!bRetail)
					{
						Types[0] = FChar::ToLower(Types[0]);
					}
					Bonus = FText::Format(LOCTEXT("ElementalBonusWithType", "{0}, {1}"), Bonus, FText::FromString(Types));
				}
				Out.AddRow(bRetail ? LOCTEXT("RetailElementalDamageBonus", "Elemental Damage Bonus")
					: LOCTEXT("RowElementalDamageBonus", "Elemental bonus"), StatSentence(Bonus, bRetail));
			}
			if (Detail.DamageMod > 0.0f && !AcItemTooltipText::IsNoBonus(Detail.DamageMod))
			{
				Out.AddRow(bRetail ? LOCTEXT("RetailDamageMod", "Damage Modifier") : LOCTEXT("RowDamageMod", "Damage modifier"),
					StatSentence(AcItemTooltipText::Bonus(Detail.DamageMod), bRetail),
					EnchantmentTone(Detail, EAcComparableStat::DamageMod));
			}
			if (Detail.WeaponTime > 0)
			{
				Out.AddRow(LOCTEXT("RowSpeed", "Speed"), AcItemTooltipText::Speed(Detail.WeaponTime, bRetail),
					EnchantmentTone(Detail, EAcComparableStat::WeaponTime));
			}
			// v164 (#4641): a missile weapon's range from its launch velocity.
			if (Lines.Has(AC_ITEM_LINES_RANGE))
			{
				const FText Yards = FText::Format(bRetail ? LOCTEXT("RetailRangeYards", "{0} yds.") : LOCTEXT("RangeYards", "{0} yds"),
					FText::AsNumber(AcItemTooltipText::MissileRangeYards(Lines.MaxVelocity)));
				Out.AddRow(LOCTEXT("RowRange", "Range"), Lines.bVelocityEstimated
					? FText::Format(bRetail ? LOCTEXT("RetailRangeEstimated", "{0} (based on STRENGTH 100)")
						: LOCTEXT("RangeEstimated", "{0} (based on Strength 100)"), Yards) : Yards);
			}
			if (Detail.WeaponOffense > 0.0f && !AcItemTooltipText::IsNoBonus(Detail.WeaponOffense))
			{
				Out.AddRow(bRetail ? LOCTEXT("RetailAttack", "Bonus to Attack Skill") : LOCTEXT("RowAttack", "Attack bonus"),
					StatSentence(AcItemTooltipText::Bonus(Detail.WeaponOffense), bRetail),
					EnchantmentTone(Detail, EAcComparableStat::WeaponOffense));
			}
		}
		if (IsPresent(Detail, EAcComparableStat::WeaponDefense) && Detail.WeaponDefense > 0.0f &&
			!AcItemTooltipText::IsNoBonus(Detail.WeaponDefense))
		{
			Out.AddRow(bRetail ? LOCTEXT("RetailMeleeDefense", "Bonus to Melee Defense")
				: LOCTEXT("RowMeleeDefense", "Melee defense bonus"),
				StatSentence(AcItemTooltipText::SmallBonus(Detail.WeaponDefense), bRetail),
				EnchantmentTone(Detail, EAcComparableStat::WeaponDefense));
		}
		// v107 (#1915): ShowDefenseModData's other two bonuses, then ShowCasterData's lines.
		const FAcItemDetailExtras& Extras = Detail.Extras;
		if (Extras.Has(AC_ITEM_DETAIL_EXTRA_MISSILE_DEFENSE) && !AcItemTooltipText::IsNoBonus(Extras.MissileDefense))
		{
			Out.AddRow(bRetail ? LOCTEXT("RetailMissileDefense", "Bonus to Missile Defense")
				: LOCTEXT("RowMissileDefense", "Missile defense"), StatSentence(AcItemTooltipText::SmallBonus(Extras.MissileDefense), bRetail));
		}
		if (Extras.Has(AC_ITEM_DETAIL_EXTRA_MAGIC_DEFENSE) && !AcItemTooltipText::IsNoBonus(Extras.MagicDefense))
		{
			Out.AddRow(bRetail ? LOCTEXT("RetailMagicDefense", "Bonus to Magic Defense")
				: LOCTEXT("RowMagicDefense", "Magic defense"), StatSentence(AcItemTooltipText::SmallBonus(Extras.MagicDefense), bRetail));
		}
		// Retail prints mana conversion as a bonus of 1 + the value (0.06 -> "+6%").
		if (Extras.Has(AC_ITEM_DETAIL_EXTRA_MANA_CONVERSION) && !AcItemTooltipText::IsNoBonus(1.0 + Extras.ManaConversion))
		{
			Out.AddRow(LOCTEXT("RowManaConversion", "Mana conversion"),
				AcItemTooltipText::Bonus(1.0 + Extras.ManaConversion), EnchantmentTone(Detail, EAcComparableStat::ManaConversion));
		}
		if (Extras.Has(AC_ITEM_DETAIL_EXTRA_ELEMENTAL_DAMAGE) && Extras.Has(AC_ITEM_DETAIL_EXTRA_CASTER_DAMAGE_TYPE) &&
			!AcItemTooltipText::IsNoBonus(Extras.ElementalDamage))
		{
			FText Bonus = AcItemTooltipText::SmallBonus(Extras.ElementalDamage);
			FString Types = AcInventoryHelpers::DamageTypeLabel(Extras.CasterDamageType).ToString();
			if (!Types.IsEmpty())
			{
				Types[0] = FChar::ToLower(Types[0]);
				Bonus = FText::Format(LOCTEXT("SpellDamageWithType", "{0}, {1}"), Bonus, FText::FromString(Types));
			}
			Out.AddRow(LOCTEXT("RowSpellDamage", "Spells vs. monsters"), Bonus,
				EnchantmentTone(Detail, EAcComparableStat::ElementalDamage));
			if (Extras.Examine.Has(AC_ITEM_EXAMINE_PLAYER_DAMAGE))
			{
				Out.AddRow(LOCTEXT("RowPlayerDamage", "Spells vs. players"), AcItemTooltipText::SmallBonus(Extras.Examine.PlayerDamage),
					EnchantmentTone(Detail, EAcComparableStat::ElementalDamage));
			}
		}
		if (Extras.Has(AC_ITEM_DETAIL_EXTRA_IMBUED_EFFECTS))
		{
			const FText Imbues = AcItemTooltipText::ImbueWords(Extras.ImbuedEffects);
			if (!Imbues.IsEmpty())
			{
				Out.AddRow(LOCTEXT("RowImbued", "Imbued"), Imbues);
			}
		}
		// v164 (#4641): the weapon block's last line: what a launcher fires, or what fires this ammunition.
		if (bEquip && (Lines.ValidLocations & MissileWeaponLocation) != 0u)
		{
			const FText Words = Lines.AmmoType == 1 ? LOCTEXT("UsesArrows", "Uses arrows as ammunition.")
				: Lines.AmmoType == 2 ? LOCTEXT("UsesQuarrels", "Uses quarrels as ammunition.")
				: Lines.AmmoType == 4 ? LOCTEXT("UsesAtlatlDarts", "Uses atlatl darts as ammunition.") : FText::GetEmpty();
			if (!Words.IsEmpty())
			{
				Out.AddNote(Words, EAcUiTone::Normal);
			}
		}
		else if (bEquip && (Lines.ValidLocations & MissileAmmoLocation) != 0u)
		{
			const FText Words = Lines.AmmoType == 1 ? LOCTEXT("AmmoForBows", "Used as ammunition by bows.")
				: Lines.AmmoType == 2 ? LOCTEXT("AmmoForCrossbows", "Used as ammunition by crossbows.")
				: Lines.AmmoType == 4 ? LOCTEXT("AmmoForAtlatls", "Used as ammunition by atlatls.") : FText::GetEmpty();
			if (!Words.IsEmpty())
			{
				Out.AddNote(Words, EAcUiTone::Normal);
			}
		}
	}

	/** Armor level and a line per damage type in the panel's words; the panel hides them at armor level 0. */
	void AppendArmor(const FContext& Context, FAcUiRichTooltipContent& Out)
	{
		const FAcUiInventoryDetail& Detail = *Context.Detail;
		if (!IsPresent(Detail, EAcComparableStat::ArmorLevel) || Detail.ArmorLevel <= 0)
		{
			return;
		}
		const bool bRetail = Context.bRetailExamination;
		Out.AddRow(bRetail ? LOCTEXT("RetailArmorLevel", "Armor Level") : LOCTEXT("RowArmorLevel", "Armor level"),
			FText::AsNumber(Detail.ArmorLevel),
			EnchantmentTone(Detail, EAcComparableStat::ArmorLevel));
		if (!IsPresent(Detail, EAcComparableStat::ArmorMod0))
		{
			return;
		}
		// The panel's order: fire before cold (ArmorMods holds cold first).
		static constexpr int32 PanelOrder[] = {0, 1, 2, 4, 3, 5, 6, 7};
		for (const int32 Index : PanelOrder)
		{
			const float Modifier = Detail.ArmorMods[Index];
			const EAcComparableStat Stat = static_cast<EAcComparableStat>(static_cast<int32>(EAcComparableStat::ArmorMod0) + Index);
			const bool bHarmful = Modifier < -0.0002f;
			const EAcUiTone Tone = bHarmful ? EAcUiTone::Negative : EnchantmentTone(Detail, Stat);
			if (bRetail && bHarmful)
			{
				Out.AddNote(RetailHarmfulProtection(Index, Detail.ArmorLevel, Modifier), Tone);
			}
			else
			{
				Out.AddRow(ProtectionLabel(Index), AcItemTooltipText::Protection(Detail.ArmorLevel, Modifier, bRetail), Tone);
			}
		}
	}

	/** Put a section heading over a block's lines. */
	static void PrependSection(FAcUiRichTooltipContent& Content, const FText& Heading)
	{
		FAcUiRichTooltipLine Line;
		Line.Kind = EAcUiRichTooltipLineKind::Section;
		Line.Text = Heading;
		Content.Lines.Insert(MoveTemp(Line), 0);
	}

	static FText SpellName(const FAcItemSpellStatus& Status)
	{
		return Status.Spell != nullptr && !Status.Spell->Name.IsEmpty() ? FText::FromString(Status.Spell->Name)
			: LOCTEXT("UnknownSpell", "Unknown spell");
	}

	/** A spell row's icon, and the red rim under it for a Reversed spell's icon without the red fill (#7821). */
	struct FSpellRowIcon
	{
		UTexture2D* Icon = nullptr;
		UMaterialInterface* Rim = nullptr;
	};

	static FSpellRowIcon SpellIcon(const FContext& Context, const FAcItemSpellStatus& Status)
	{
		FSpellRowIcon Row;
		if (Context.Domain != nullptr && Status.Spell != nullptr && Status.Spell->IconId != 0)
		{
			// The filled icon alone, no bubble or mark (#2334 decision 3a).
			Row.Icon = Context.Domain->ResolveSpellIcon(static_cast<uint32>(Status.Spell->IconId),
				AcSpellIconArt::IsReversed(static_cast<uint32>(Status.Spell->Bitfield)), &Row.Rim);
		}
		return Row;
	}

	static FText MoreNote(int32 Hidden, bool bTruncated)
	{
		if (bTruncated)
		{
			return LOCTEXT("MoreThanListed", "and more than can be listed");
		}
		return FText::Format(LOCTEXT("AndMore", "and {0} more"), FText::AsNumber(Hidden));
	}

	/**
	 * After a listed spell's row (RowIndex in Block): a place a column may start before the row (not
	 * before a block's first), and in full detail its description as a muted note, shortened to the
	 * step's lines, unless its Rank (its place in the list, the item's own spells first) is past those
	 * the step keeps (Context). Notes whether a description was there to show (bOutHasDescription),
	 * full detail or not, and whether the step left one out (bOutLeftOut).
	 */
	static void AddSpellDetail(const FContext& Context, const FAcItemSpellStatus& Status, FLines& Block, int32 RowIndex,
		int32 Rank, bool& bOutHasDescription, bool& bOutLeftOut)
	{
		if (RowIndex > 0)
		{
			Block.BreakPoints.Add(RowIndex);
		}
		if (!Status.Spell || Status.Spell->Description.IsEmpty())
		{
			return;
		}
		bOutHasDescription = true;
		if (!Context.bFullDetail || Context.bOmitDescriptions)
		{
			return;
		}
		if (Context.DescriptionsKept >= 0 && Rank >= Context.DescriptionsKept)
		{
			bOutLeftOut = true;
			return;
		}
		const FText Description = FText::FromString(Status.Spell->Description);
		const FText Shown = Context.DescriptionLines < 0 ? Description
			: UAcUiRichTooltip::ShortenNote(Description, Context.DescriptionLines, Context.DescriptionMeasure);
		if (Context.SeparateDescriptions)
		{
			// #7751: away from the list, so the description names the spell it belongs to, in the text colour over its
			// muted words (a row's label is muted too, and read as one block with them).
			Context.SeparateDescriptions->AddNote(SpellName(Status), EAcUiTone::Normal);
			Context.SeparateDescriptions->AddNote(Shown, EAcUiTone::Muted);
			return;
		}
		Block.Content.AddNote(Shown, EAcUiTone::Muted);
	}

	/** #7751: a count is past a row limit (a negative limit has none). */
	static bool IsPastRowLimit(int32 Count, int32 Limit)
	{
		return Limit >= 0 && Count > Limit;
	}

	/** Put a section heading over a block that may already hold its break points. */
	static void PrependSection(FLines& Block, const FText& Heading)
	{
		PrependSection(Block.Content, Heading);
		for (int32& BreakPoint : Block.BreakPoints)
		{
			++BreakPoint;
		}
	}

	/**
	 * The item's own spells, each marked Active while it works on the player, then its mana and
	 * spellcraft; and, separately, the enchantments on it with their time left (the panel's
	 * "Spells" and "Enchantments"). In full detail each listed spell's description follows its row
	 * (the caps stay). bOutHasDescription: a listed spell has a description Ctrl would show;
	 * bOutLeftOut: the step left one out. Built inside the provider call: a status's spell points into
	 * the Magic model until its next snapshot.
	 */
	void AppendMagic(const FContext& Context, FLines& SpellsBlock, FLines& EnchantmentsBlock, bool& bOutHasDescription,
		bool& bOutLeftOut, FRetailMagicParagraphs* OutRetailParagraphs)
	{
		const FAcUiInventoryDetail& Detail = *Context.Detail;
		FAcUiRichTooltipContent& Spells = SpellsBlock.Content;
		FAcUiRichTooltipContent& Enchantments = EnchantmentsBlock.Content;
		FAcUiRichTooltipContent& Facts = OutRetailParagraphs ? OutRetailParagraphs->Facts : Spells;
		TArray<FText> SummaryNames;
		if (Detail.MagicState == static_cast<int32>(AC_ITEM_DETAIL_FAILED))
		{
			Spells.AddNote(LOCTEXT("SpellsFailed", "Its spells could not be read."), EAcUiTone::Warning);
		}
		const bool bTruncated = (Detail.Flags & AC_ITEM_DETAIL_FLAG_SPELLS_TRUNCATED) != 0;
		int32 OwnCount = 0;
		int32 EnchantmentCount = 0;
		if (Detail.MagicState == static_cast<int32>(AC_ITEM_DETAIL_KNOWN))
		{
			const double Now = FPlatformTime::Seconds();
			for (const int64 Listed : Detail.Spells)
			{
				FAcItemSpellStatus Status;
				if (Context.Magic != nullptr)
				{
					Status = Context.Magic->DescribeItemSpell(Context.Item.Iid, Listed, Context.Item.bWielded);
				}
				else
				{
					Status.bEnchantment = (static_cast<uint32>(Listed) & 0x80000000u) != 0u;
					Status.Activity = Status.bEnchantment ? EAcItemSpellActivity::Active : EAcItemSpellActivity::Unknown;
				}
				const FText Name = SpellName(Status);
				const EAcUiTone NameTone = Status.Spell != nullptr ? EAcUiTone::Normal : EAcUiTone::Muted;
				if (!Status.bEnchantment)
				{
					if (OutRetailParagraphs && Status.Spell && !Status.Spell->Name.IsEmpty())
					{
						SummaryNames.Add(Name);
					}
					if (IsPastRowLimit(++OwnCount, Context.OwnSpellRowLimit))
					{
						continue;
					}
					const bool bActive = Status.Activity == EAcItemSpellActivity::Active;
					const int32 RowIndex = OwnCount > 1 ? Spells.Lines.Num() : 0;
					const FSpellRowIcon Icon = SpellIcon(Context, Status);
					Spells.AddRow(Name, bActive ? LOCTEXT("SpellActive", "Active") : FText::GetEmpty(),
						bActive ? EAcUiTone::Accent : NameTone, Icon.Icon, Icon.Rim);
					AddSpellDetail(Context, Status, SpellsBlock, RowIndex, OwnCount - 1, bOutHasDescription, bOutLeftOut);
					continue;
				}
				if (IsPastRowLimit(++EnchantmentCount, Context.EnchantmentRowLimit))
				{
					continue;
				}
				// The enchantment's own spell says which way it cuts (the client's helpful bit), whether or
				// not it is also on the player: an item-cast Brittlemail is harmful.
				bool bHarmful = Status.Spell != nullptr && !Status.Spell->bHelpful;
				if (Context.Magic != nullptr)
				{
					for (const FAcMagicEffectValue* Effect : Context.Magic->FindEffects(Status.SpellId))
					{
						bHarmful |= Effect->Classification == EAcMagicEffectClassification::Harmful;
					}
				}
				const double Received = Context.Magic != nullptr ? Context.Magic->GetObservedSeconds() : Now;
				const int32 RowIndex = EnchantmentCount > 1 ? Enchantments.Lines.Num() : 0;
				const FSpellRowIcon Icon = SpellIcon(Context, Status);
				Enchantments.AddRow(Name, Status.bTimed
						? AcItemTooltipText::TimeLeft(Status.RemainingSeconds - (Now - Received))
						: LOCTEXT("EnchantmentActive", "Active"),
					bHarmful ? EAcUiTone::Negative : EAcUiTone::Accent, Icon.Icon, Icon.Rim);
				AddSpellDetail(Context, Status, EnchantmentsBlock, RowIndex, Context.OwnListed + EnchantmentCount - 1,
					bOutHasDescription, bOutLeftOut);
			}
		}
		const bool bOwnPastLimit = IsPastRowLimit(OwnCount, Context.OwnSpellRowLimit);
		const bool bEnchantmentsPastLimit = IsPastRowLimit(EnchantmentCount, Context.EnchantmentRowLimit);
		if (bOwnPastLimit || (bTruncated && !bEnchantmentsPastLimit))
		{
			Spells.AddNote(MoreNote(bOwnPastLimit ? OwnCount - Context.OwnSpellRowLimit : 0, bTruncated), EAcUiTone::Muted);
		}
		if (bEnchantmentsPastLimit)
		{
			// A clipped list may hide more of either kind, so no count is exact then.
			Enchantments.AddNote(MoreNote(EnchantmentCount - Context.EnchantmentRowLimit, bTruncated), EAcUiTone::Muted);
		}
		if (Detail.HasValue(AC_ITEM_DETAIL_VALUE_CURRENT_MANA))
		{
			const int32 Mana = Detail.Values[AC_ITEM_DETAIL_VALUE_CURRENT_MANA];
			Facts.AddRow(LOCTEXT("RowMana", "Mana"), Detail.HasValue(AC_ITEM_DETAIL_VALUE_MAXIMUM_MANA)
				? FText::Format(LOCTEXT("ManaOfCapacity", "{0} / {1}"), FText::AsNumber(Mana),
					FText::AsNumber(Detail.Values[AC_ITEM_DETAIL_VALUE_MAXIMUM_MANA]))
				: FText::AsNumber(Mana));
			if (Mana <= 0 && Context.Item.bWielded && OwnCount > 0)
			{
				Facts.AddNote(LOCTEXT("OutOfMana", "Out of mana: its spells have stopped."), EAcUiTone::Warning);
			}
		}
		if (Detail.HasValue(AC_ITEM_DETAIL_VALUE_SPELLCRAFT))
		{
			Facts.AddRow(LOCTEXT("RowSpellcraft", "Spellcraft"), FText::AsNumber(Detail.Values[AC_ITEM_DETAIL_VALUE_SPELLCRAFT]));
		}
		// v107 (#1915): ShowMagicInfo's "Mana Cost" line: the rate when the item has one, else the points.
		if (Detail.HasValue(AC_ITEM_DETAIL_VALUE_MANA_RATE_SECONDS) && Detail.Values[AC_ITEM_DETAIL_VALUE_MANA_RATE_SECONDS] > 0)
		{
			Facts.AddRow(LOCTEXT("RowManaCost", "Mana cost"),
				AcItemTooltipText::ManaCostPerSeconds(Detail.Values[AC_ITEM_DETAIL_VALUE_MANA_RATE_SECONDS]));
		}
		else if (Detail.HasValue(AC_ITEM_DETAIL_VALUE_ITEM_MANA_COST) && Detail.Values[AC_ITEM_DETAIL_VALUE_ITEM_MANA_COST] > 0)
		{
			Facts.AddRow(LOCTEXT("RowManaCost", "Mana cost"), FText::AsNumber(Detail.Values[AC_ITEM_DETAIL_VALUE_ITEM_MANA_COST]));
			// #4641: retail's "(Can be reduced by the Mana Conversion skill)" under a positive cost.
			Facts.AddNote(LOCTEXT("ManaCostConversion", "Mana Conversion can reduce it."), EAcUiTone::Muted);
		}
		if (OwnCount > 0)
		{
			if (OutRetailParagraphs)
			{
				OutRetailParagraphs->Summary.AddRow(LOCTEXT("SectionSpells", "Spells"),
					SummaryNames.IsEmpty() ? LOCTEXT("RetailUnknownSpells", "unknown.")
						: FText::Join(LOCTEXT("RetailSpellSummarySeparator", ", "), SummaryNames));
			}
			PrependSection(SpellsBlock, OutRetailParagraphs ? LOCTEXT("RetailSpellDescriptions", "Spell Descriptions:")
				: LOCTEXT("SectionSpells", "Spells"));
		}
		if (EnchantmentCount > 0)
		{
			PrependSection(EnchantmentsBlock, OutRetailParagraphs ? LOCTEXT("RetailEnchantments", "Enchantments:")
				: LOCTEXT("SectionEnchantments", "Enchantments"));
		}
	}

	/** Warning when the player is known to fall short, Normal when they meet it or it is unknown. */
	static EAcUiTone RequirementTone(bool bKnown, int32 Have, int32 Need)
	{
		return bKnown && Have < Need ? EAcUiTone::Warning : EAcUiTone::Normal;
	}

	/** The wield requirement's words and whether the player falls short; empty when it cannot be named. */
	static FText WieldRequirement(const FContext& Context, int32 Kind, int32 Id, int32 Need, int32 Index, EAcUiTone& OutTone)
	{
		const UAcCharacterModel* Character = Context.Character != nullptr && Context.Character->IsValid() ? Context.Character : nullptr;
		OutTone = EAcUiTone::Normal;
		const FText Number = FText::AsNumber(Need);
		switch (Kind)
		{
		case 9:
		case 10:
		case 11:
		{
			const FAcItemExamine& Examine = Context.Detail->Extras.Examine;
			if (!Examine.Has(AC_ITEM_EXAMINE_REQUIREMENT_1 << Index))
			{
				return FText::GetEmpty();
			}
			const FText Name = FText::FromString(Examine.RequirementNames[Index]);
			return FText::Format(Kind == 11 ? LOCTEXT("WieldCreatureType", "{0} type") :
				LOCTEXT("WieldNamed", "{0} {1}"), Name, Number);
		}
		case WieldSkill:
		case WieldBaseSkill:
		case WieldTraining:
		{
			FAcCharacterSkillValue Skill;
			if (Character == nullptr || !Character->FindSkill(Id, Skill) || Skill.Name.IsEmpty())
			{
				return FText::GetEmpty();
			}
			const FText Name = FText::FromString(Skill.Name);
			if (Kind == WieldTraining)
			{
				OutTone = RequirementTone(true, static_cast<int32>(Skill.AdvancementClass), Need);
				return FText::Format(Need >= static_cast<int32>(EAcCharacterAdvancementClass::Specialized)
					? LOCTEXT("WieldSpecialized", "Specialized {0}") : LOCTEXT("WieldTrained", "Trained {0}"), Name);
			}
			const bool bBase = Kind == WieldBaseSkill;
			OutTone = RequirementTone(true, bBase ? Skill.BaseValue : Skill.EffectiveValue, Need);
			return FText::Format(bBase ? LOCTEXT("WieldBaseNamed", "Base {0} {1}") : LOCTEXT("WieldNamed", "{0} {1}"), Name, Number);
		}
		case WieldAttribute:
		case WieldBaseAttribute:
		{
			const FText Name = AcItemTooltipText::AttributeName(Id);
			if (Name.IsEmpty())
			{
				return FText::GetEmpty();
			}
			const bool bBase = Kind == WieldBaseAttribute;
			FAcCharacterStatValue Attribute;
			const bool bKnown = Character != nullptr && Character->FindPrimary(Id, Attribute);
			OutTone = RequirementTone(bKnown, bBase ? Attribute.BaseValue : Attribute.EffectiveValue, Need);
			return FText::Format(bBase ? LOCTEXT("WieldBaseNamed", "Base {0} {1}") : LOCTEXT("WieldNamed", "{0} {1}"), Name, Number);
		}
		case WieldVital:
		case WieldBaseVital:
		{
			const FText Name = AcItemTooltipText::VitalName(Id);
			if (Name.IsEmpty())
			{
				return FText::GetEmpty();
			}
			const bool bBase = Kind == WieldBaseVital;
			FAcCharacterStatValue Vital;
			const bool bKnown = Character != nullptr && Character->FindVital(Id, Vital);
			OutTone = RequirementTone(bKnown, bBase ? Vital.BaseValue : Vital.EffectiveValue, Need);
			return FText::Format(bBase ? LOCTEXT("WieldBaseNamed", "Base {0} {1}") : LOCTEXT("WieldNamed", "{0} {1}"), Name, Number);
		}
		case WieldLevel:
			OutTone = RequirementTone(Character != nullptr, Character != nullptr ? Character->GetLevel() : 0, Need);
			return FText::Format(LOCTEXT("WieldLevel", "Level {0}"), Number);
		case WieldHeritage:
		{
			// Retail's "Wield requires %s race" (ShowWieldRequirements): the heritage is the skill type.
			const FText Race = AcItemTooltipText::HeritageName(Id);
			if (Race.IsEmpty())
			{
				return FText::GetEmpty();
			}
			const UAcUiInventoryModel* Inventory = Context.Domain != nullptr ? Context.Domain->GetModel() : nullptr;
			if (Inventory != nullptr && Inventory->IsHeritageKnown() && Inventory->GetHeritageGroup() != Id)
			{
				OutTone = EAcUiTone::Warning;
			}
			return FText::Format(LOCTEXT("WieldRace", "{0} race"), Race);
		}
		default:
			return FText::GetEmpty();
		}
	}

	/** What it takes to wield it and to use its magic (the panel's usage lines), Warning where the player falls short. */
	/** #3832: ShowLevelLimitInfo's restriction in its words ("Level 10", "Levels 10 to 20", "Level 10 or greater"). */
	FText LevelRestriction(const FAcItemUse& Use)
	{
		const bool bMin = Use.Has(AC_ITEM_USE_MIN_LEVEL);
		const bool bMax = Use.Has(AC_ITEM_USE_MAX_LEVEL);
		if (bMin && bMax)
		{
			return Use.MinLevel == Use.MaxLevel
				? FText::Format(LOCTEXT("RestrictedLevel", "Level {0}"), FText::AsNumber(Use.MinLevel))
				: FText::Format(LOCTEXT("RestrictedLevels", "Levels {0} to {1}"), FText::AsNumber(Use.MinLevel), FText::AsNumber(Use.MaxLevel));
		}
		if (bMin)
		{
			return FText::Format(LOCTEXT("RestrictedLevelOrGreater", "Level {0} or greater"), FText::AsNumber(Use.MinLevel));
		}
		return bMax ? FText::Format(LOCTEXT("RestrictedLevelOrBelow", "Level {0} or below"), FText::AsNumber(Use.MaxLevel))
			: FText::GetEmpty();
	}

	bool IsOutsideLevelRestriction(const FAcItemUse& Use, int32 Level)
	{
		return (Use.Has(AC_ITEM_USE_MIN_LEVEL) && Level < Use.MinLevel) || (Use.Has(AC_ITEM_USE_MAX_LEVEL) && Level > Use.MaxLevel);
	}

	void AppendRequirements(const FContext& Context, FAcUiRichTooltipContent& Out)
	{
		const FAcUiInventoryDetail& Detail = *Context.Detail;
		const UAcCharacterModel* Character = Context.Character != nullptr && Context.Character->IsValid() ? Context.Character : nullptr;
		// #3832: retail's level restriction (ShowLevelLimitInfo) comes before the wield requirements.
		const FAcItemUse& Use = Detail.Extras.Use;
		const FText Restriction = LevelRestriction(Use);
		if (!Restriction.IsEmpty())
		{
			const int32 Level = Character != nullptr ? Character->GetLevel() : 0;
			const bool bOutside = Character != nullptr && IsOutsideLevelRestriction(Use, Level);
			Out.AddRow(LOCTEXT("RowRestrictedTo", "Restricted to"), Restriction, bOutside ? EAcUiTone::Warning : EAcUiTone::Normal);
		}
		// v164 (#4641): retail's first wield line, the one wielder it allows (bool 85, string 25).
		const FAcItemLines& Lines = Detail.Extras.Lines;
		const FText Allowed = Lines.Has(AC_ITEM_LINES_ALLOWED_NAME) && !Lines.AllowedName.IsEmpty()
			? FText::FromString(Lines.AllowedName) : LOCTEXT("OriginalOwner", "The original owner");
		if (Lines.Has(AC_ITEM_LINES_ALLOWED_WIELDER))
		{
			Out.AddRow(LOCTEXT("RowWield", "Wield"), Allowed);
		}
		if (Detail.HasValue(AC_ITEM_DETAIL_VALUE_WIELD_REQUIREMENTS) && Detail.HasValue(AC_ITEM_DETAIL_VALUE_WIELD_DIFFICULTY))
		{
			EAcUiTone Tone = EAcUiTone::Normal;
			const FText Words = WieldRequirement(Context, Detail.Values[AC_ITEM_DETAIL_VALUE_WIELD_REQUIREMENTS],
				ValueOr(Detail, AC_ITEM_DETAIL_VALUE_WIELD_SKILL_TYPE, 0), Detail.Values[AC_ITEM_DETAIL_VALUE_WIELD_DIFFICULTY], 0, Tone);
			if (!Words.IsEmpty())
			{
				Out.AddRow(LOCTEXT("RowWield", "Wield"), Words, Tone);
			}
		}
		// v107 (#1915): ShowWieldRequirements' requirements 2-4 read the same way as the first.
		const FAcItemDetailExtras& Extras = Detail.Extras;
		for (int32 Index = 0; Index < 3; ++Index)
		{
			if (!Extras.Has(AC_ITEM_DETAIL_EXTRA_REQUIREMENT_2 << Index))
			{
				continue;
			}
			const FAcItemDetailExtras::FRequirement& Requirement = Extras.Requirements[Index];
			EAcUiTone Tone = EAcUiTone::Normal;
			const FText Words = WieldRequirement(Context, Requirement.Kind, Requirement.SkillType, Requirement.Difficulty, Index + 1, Tone);
			if (!Words.IsEmpty())
			{
				Out.AddRow(LOCTEXT("RowWield", "Wield"), Words, Tone);
			}
		}
		// #3832: ShowUsageLimitInfo's requirements to use it: a level, a skill at a level, a specialized skill.
		if (Use.Has(AC_ITEM_USE_LEVEL))
		{
			Out.AddRow(LOCTEXT("RowUse", "Use"), FText::Format(LOCTEXT("UseLevel", "Level {0}"), FText::AsNumber(Use.UseLevel)),
				RequirementTone(Character != nullptr, Character != nullptr ? Character->GetLevel() : 0, Use.UseLevel));
		}
		if (Use.Has(AC_ITEM_USE_SKILL))
		{
			FAcCharacterSkillValue Skill;
			const bool bKnown = Character != nullptr && Character->FindSkill(Use.UseSkill, Skill);
			const FString& Name = Use.UseSkillName.IsEmpty() ? Skill.Name : Use.UseSkillName;
			const FText SkillName = Name.IsEmpty() ? LOCTEXT("UnknownUseSkill", "Unknown Skill") : FText::FromString(Name);
			Out.AddRow(LOCTEXT("RowUse", "Use"), FText::Format(LOCTEXT("UseSkill", "{0} {1}"), SkillName,
				FText::AsNumber(Use.UseSkillLevel)), RequirementTone(bKnown, Skill.EffectiveValue, Use.UseSkillLevel));
		}
		if (Use.Has(AC_ITEM_USE_SPECIALIZED))
		{
			FAcCharacterSkillValue Skill;
			const bool bKnown = Character != nullptr && Character->FindSkill(Use.SpecializedSkill, Skill);
			const FString& Name = Use.SpecializedSkillName.IsEmpty() ? Skill.Name : Use.SpecializedSkillName;
			const FText SkillName = Name.IsEmpty() ? LOCTEXT("UnknownUseSkill", "Unknown Skill") : FText::FromString(Name);
			Out.AddRow(LOCTEXT("RowUse", "Use"), FText::Format(LOCTEXT("UseSpecialized", "Specialized {0}"),
				SkillName),
				bKnown && Skill.AdvancementClass != EAcCharacterAdvancementClass::Specialized ? EAcUiTone::Warning : EAcUiTone::Normal);
		}
		// ShowItemLevelInfo, between the use requirements and the activation requirements: the item's level, then
		// (v164, #4641) the cloak's proc (int 352 == 2; retail writes the 200 itself).
		if (Extras.Has(AC_ITEM_DETAIL_EXTRA_ITEM_LEVEL) && Extras.ItemMaxLevel > 0)
		{
			Out.AddRow(LOCTEXT("RowItemLevel", "Item level"), FText::Format(LOCTEXT("ItemLevelOf", "{0} / {1}"),
				FText::AsNumber(Extras.ItemLevel), FText::AsNumber(Extras.ItemMaxLevel)));
			if (Extras.Examine.Has(AC_ITEM_EXAMINE_XP))
			{
				Out.AddRow(LOCTEXT("RowItemExperience", "Item XP"), FText::Format(LOCTEXT("ItemExperienceOf", "{0} / {1}"),
					FText::AsNumber(Extras.Examine.TotalExperience), FText::AsNumber(Extras.Examine.NextLevelExperience)));
			}
		}
		if (Lines.Has(AC_ITEM_LINES_CLOAK))
		{
			Out.AddNote(LOCTEXT("CloakProc", "This cloak has a chance to reduce an incoming attack by 200 damage."),
				EAcUiTone::Normal);
		}
		if (Detail.HasValue(AC_ITEM_DETAIL_VALUE_ARCANE_LORE) && Detail.Values[AC_ITEM_DETAIL_VALUE_ARCANE_LORE] > 0)
		{
			const int32 Need = Detail.Values[AC_ITEM_DETAIL_VALUE_ARCANE_LORE];
			FAcCharacterSkillValue Lore;
			const bool bKnown = Character != nullptr && Character->FindSkill(ArcaneLoreSkillId, Lore);
			Out.AddRow(LOCTEXT("RowActivation", "Activation"), FText::Format(LOCTEXT("ActivationArcaneLore", "Arcane Lore {0}"),
				FText::AsNumber(Need)), RequirementTone(bKnown, Lore.EffectiveValue, Need));
		}
		// v164 (#4641): ShowActivationRequirements' Allegiance Rank and heritage, between the lore and the skill.
		if (Lines.Has(AC_ITEM_LINES_ALLEGIANCE_RANK))
		{
			Out.AddRow(LOCTEXT("RowActivation", "Activation"), FText::Format(LOCTEXT("ActivationAllegianceRank",
				"Allegiance Rank {0}"), FText::AsNumber(Lines.AllegianceRank)));
		}
		if (Lines.Has(AC_ITEM_LINES_HERITAGE))
		{
			Out.AddRow(LOCTEXT("RowActivation", "Activation"), FText::FromString(Lines.HeritageName));
		}
		if (Detail.HasValue(AC_ITEM_DETAIL_VALUE_SKILL_LEVEL_LIMIT) && Detail.Values[AC_ITEM_DETAIL_VALUE_SKILL_LEVEL_LIMIT] > 0)
		{
			const int32 Need = Detail.Values[AC_ITEM_DETAIL_VALUE_SKILL_LEVEL_LIMIT];
			FAcCharacterSkillValue Skill;
			const bool bKnown = Character != nullptr && Detail.HasValue(AC_ITEM_DETAIL_VALUE_ACTIVATION_SKILL) &&
				Character->FindSkill(Detail.Values[AC_ITEM_DETAIL_VALUE_ACTIVATION_SKILL], Skill) && !Skill.Name.IsEmpty();
			Out.AddRow(LOCTEXT("RowActivation", "Activation"), FText::Format(LOCTEXT("ActivationSkill", "{0} {1}"),
				bKnown ? FText::FromString(Skill.Name) : LOCTEXT("ActivationSkillUnknown", "Skill"), FText::AsNumber(Need)),
				RequirementTone(bKnown, Skill.EffectiveValue, Need));
		}
		// v164 (#4641): then an attribute and a vital at a level, and whom alone it activates for.
		if (Lines.Has(AC_ITEM_LINES_ATTRIBUTE))
		{
			Out.AddRow(LOCTEXT("RowActivation", "Activation"), FText::Format(LOCTEXT("ActivationAttribute", "{0} {1}"),
				FText::FromString(Lines.AttributeName), FText::AsNumber(Lines.AttributeLevel)));
		}
		if (Lines.Has(AC_ITEM_LINES_VITAL))
		{
			Out.AddRow(LOCTEXT("RowActivation", "Activation"), FText::Format(LOCTEXT("ActivationVital", "{0} {1}"),
				FText::FromString(Lines.VitalName), FText::AsNumber(Lines.VitalLevel)));
		}
		if (Lines.Has(AC_ITEM_LINES_ALLOWED_ACTIVATOR))
		{
			Out.AddNote(Lines.Has(AC_ITEM_LINES_ALLOWED_NAME) && !Lines.AllowedName.IsEmpty()
				? FText::Format(LOCTEXT("OnlyActivatedBy", "Only {0} can activate it."), FText::FromString(Lines.AllowedName))
				: LOCTEXT("OnlyOriginalOwnerActivates", "Only its original owner can activate it."), EAcUiTone::Normal);
		}
		if (!Out.IsEmpty())
		{
			PrependSection(Out, LOCTEXT("SectionRequirements", "Requirements"));
		}
	}

	/** #3832: retail's word for a lock's difficulty from the lockpick chance (AppraisalSystem::LockpickSuccessPercentToString). */
	static FText LockDifficulty(int32 Chance)
	{
		if (Chance < 0)
		{
			return FText::GetEmpty();
		}
		return Chance == 0 ? LOCTEXT("LockImpossible", "impossible")
			: Chance < 5 ? LOCTEXT("LockRidiculous", "ridiculously difficult")
			: Chance < 15 ? LOCTEXT("LockExtreme", "extremely difficult")
			: Chance < 35 ? LOCTEXT("LockQuite", "quite difficult")
			: Chance < 50 ? LOCTEXT("LockDifficult", "difficult")
			: Chance < 70 ? LOCTEXT("LockChallenging", "challenging")
			: Chance < 85 ? LOCTEXT("LockMild", "mildly challenging")
			: Chance < 95 ? LOCTEXT("LockEasy", "easy")
			: LOCTEXT("LockTrivial", "trivial");
	}

	/** #3832: what retail's boost line says a consumable does to a vital (BoosterEnum 2, 4, 6); empty for another. */
	static FText BoostLine(int32 Vital, int32 Value)
	{
		const bool bRestores = Value >= 0;
		const FText Amount = FText::AsNumber(bRestores ? static_cast<int64>(Value) : -static_cast<int64>(Value));
		switch (Vital)
		{
		case 2:
			return bRestores ? FText::Format(LOCTEXT("RestoresHealth", "Restores {0} Health when used."), Amount)
				: FText::Format(LOCTEXT("DepletesHealth", "Depletes {0} Health when used."), Amount);
		case 4:
			return bRestores ? FText::Format(LOCTEXT("RestoresStamina", "Restores {0} Stamina when consumed."), Amount)
				: FText::Format(LOCTEXT("DepletesStamina", "Depletes {0} Stamina when consumed."), Amount);
		case 6:
			return bRestores ? FText::Format(LOCTEXT("RestoresMana", "Restores {0} Mana when used."), Amount)
				: FText::Format(LOCTEXT("DepletesMana", "Depletes {0} Mana when used."), Amount);
		default:
			return FText::GetEmpty();
		}
	}

	static FText Percent(int32 Value)
	{
		return FText::Format(LOCTEXT("PercentValue", "{0}%"), FText::AsNumber(Value));
	}

	/** v163: a portal's restrictions, after its destination (the bridge sends int 111 whenever the appraisal has it). */
	static void AppendPortalRestrictions(const FContext& Context, FAcUiRichTooltipContent& Out)
	{
		const FAcItemUse& Use = Context.Detail->Extras.Use;
		if (!Use.Has(AC_ITEM_USE_PORTAL))
		{
			return;
		}
		const uint32 Bits = Use.PortalBitmask;
		// v163: retail's lines in retail's order (PK, Lite PK, Non-PK, recall, summon); the rest the server also
		// enforces, worded here because retail never printed them.
		if (Bits == 0u)
		{
			Out.AddNote(LOCTEXT("PortalClosed", "No one may use this portal."), EAcUiTone::Warning);
			return;
		}
		if ((Bits & AC_PORTAL_NO_PK) != 0u)
		{
			Out.AddNote(LOCTEXT("PortalNoPk", "Player Killers may not use this portal."), EAcUiTone::Normal);
		}
		if ((Bits & AC_PORTAL_NO_PK_LITE) != 0u)
		{
			Out.AddNote(LOCTEXT("PortalNoPkLite", "Lite Player Killers may not use this portal."), EAcUiTone::Normal);
		}
		if ((Bits & AC_PORTAL_NO_NPK) != 0u)
		{
			Out.AddNote(LOCTEXT("PortalNoNpk", "Non-Player Killers may not use this portal."), EAcUiTone::Normal);
		}
		if ((Bits & AC_PORTAL_ONLY_OLTHOI) != 0u)
		{
			Out.AddNote(LOCTEXT("PortalOnlyOlthoi", "Only Olthoi may use this portal."), EAcUiTone::Normal);
		}
		if ((Bits & AC_PORTAL_NO_VITAE) != 0u)
		{
			const bool bHasVitae = Context.Character != nullptr && Context.Character->GetVitae().bPresent;
			Out.AddNote(LOCTEXT("PortalNoVitae", "You may not use this portal while you have vitae."),
				bHasVitae ? EAcUiTone::Warning : EAcUiTone::Normal);
		}
		if ((Bits & AC_PORTAL_NO_RECALL) != 0u)
		{
			Out.AddNote(LOCTEXT("PortalNoRecall", "This portal cannot be recalled nor linked to."), EAcUiTone::Normal);
		}
		if ((Bits & AC_PORTAL_NO_SUMMON) != 0u)
		{
			Out.AddNote(LOCTEXT("PortalNoSummon", "This portal cannot be summoned."), EAcUiTone::Normal);
		}
	}

	void AppendUsage(const FContext& Context, FAcUiRichTooltipContent& Out)
	{
		const FAcItemUse& Use = Context.Detail->Extras.Use;
		const FString UseText = Use.UseText.TrimStartAndEnd();
		if (Use.Has(AC_ITEM_USE_TEXT) && !UseText.IsEmpty())
		{
			Out.AddNote(FText::FromString(UseText), EAcUiTone::Normal);
		}
		if (Use.Has(AC_ITEM_USE_DESTINATION) && !Use.Destination.IsEmpty())
		{
			Out.AddRow(LOCTEXT("RowDestination", "Destination"), FText::FromString(Use.Destination));
		}
		AppendPortalRestrictions(Context, Out);
	}

	void AppendRemainingUses(const FAcItemUse& Use, FAcUiRichTooltipContent& Out)
	{
		if (Use.Has(AC_ITEM_USE_UNLIMITED))
		{
			Out.AddRow(LOCTEXT("RowUsesRemaining", "Uses remaining"), LOCTEXT("UsesUnlimited", "Unlimited"));
		}
		else if (Use.Has(AC_ITEM_USE_STRUCTURE))
		{
			Out.AddRow(LOCTEXT("RowUsesRemaining", "Uses remaining"), FText::AsNumber(Use.Structure));
		}
		else if (Use.Has(AC_ITEM_USE_UNKNOWN_USES))
		{
			Out.AddRow(LOCTEXT("RowUsesRemaining", "Uses remaining"), LOCTEXT("UsesUnknown", "Unknown"), EAcUiTone::Muted);
		}
	}

	void AppendUse(const FContext& Context, FAcUiRichTooltipContent& Out, bool bIncludeBookPageCount)
	{
		const FAcItemUse& Use = Context.Detail->Extras.Use;
		if (Use.Has(AC_ITEM_USE_BOOST))
		{
			const FText Line = BoostLine(Use.BoosterVital, Use.BoostValue);
			if (!Line.IsEmpty())
			{
				Out.AddNote(Line, Use.BoostValue >= 0 ? EAcUiTone::Positive : EAcUiTone::Negative);
			}
		}
		if (Use.Has(AC_ITEM_USE_HEALING_BONUS))
		{
			Out.AddRow(LOCTEXT("RowHealingBonus", "Healing skill bonus"), FText::AsNumber(Use.BoostValue));
		}
		if (Use.Has(AC_ITEM_USE_RESTORATION))
		{
			Out.AddRow(LOCTEXT("RowRestorationBonus", "Restoration bonus"), Percent(Use.RestorationPercent));
		}
		if (Use.Has(AC_ITEM_USE_CAPACITY) && Context.bRetailExamination)
		{
			const int32 Items = Use.ItemsCapacity;
			const int32 Containers = Use.ContainersCapacity;
			if (Items > 0 || Containers > 0)
			{
				Out.AddSeparator();
				Out.AddNote(Items > 0 && Containers > 0
					? FText::Format(LOCTEXT("RetailCapacityBoth", "Can hold up to {0} items and {1} containers."), Items, Containers)
					: Items > 0 ? FText::Format(LOCTEXT("RetailCapacityItems", "Can hold up to {0} items."), Items)
					: FText::Format(LOCTEXT("RetailCapacityContainers", "Can hold up to {0} containers."), Containers));
			}
		}
		else if (Use.Has(AC_ITEM_USE_CAPACITY))
		{
			const int32 Items = Use.ItemsCapacity;
			const int32 Containers = Use.ContainersCapacity;
			Out.AddRow(LOCTEXT("RowCapacity", "Capacity"), Items > 0 && Containers > 0
				? FText::Format(LOCTEXT("CapacityBoth",
					"{0} {0}|plural(one=item,other=items) and {1} {1}|plural(one=container,other=containers)"), Items, Containers)
				: Items > 0 ? FText::Format(LOCTEXT("CapacityItems", "{0} {0}|plural(one=item,other=items)"), Items)
				: FText::Format(LOCTEXT("CapacityContainers", "{0} {0}|plural(one=container,other=containers)"), Containers));
		}
		if (bIncludeBookPageCount && Use.Has(AC_ITEM_USE_PAGES))
		{
			Out.AddRow(LOCTEXT("RowPages", "Pages"), FText::Format(LOCTEXT("PagesFull", "{0} of {1} full"),
				FText::AsNumber(Use.PagesUsed), FText::AsNumber(Use.PagesMax)));
		}
		// A lock's state and how hard it looks to pick; without one, a lockpick's bonus.
		if (Use.Has(AC_ITEM_USE_LOCK))
		{
			Out.AddRow(LOCTEXT("RowLock", "Lock"), Use.Locked != 0 ? LOCTEXT("Locked", "Locked") : LOCTEXT("Unlocked", "Unlocked"));
			if (Use.Locked != 0 && !Use.Has(AC_ITEM_USE_LOCK_RESISTANCE))
			{
				Out.AddNote(LOCTEXT("LockUnknown", "You can't tell how hard the lock is to pick."));
			}
			else if (Use.Locked != 0 && Use.Has(AC_ITEM_USE_LOCKPICK_CHANCE))
			{
				const FText Difficulty = LockDifficulty(Use.LockpickChance);
				if (!Difficulty.IsEmpty())
				{
					Out.AddNote(FText::Format(LOCTEXT("LockLooks", "The lock looks {0} to pick (Resistance {1})."), Difficulty,
						FText::AsNumber(Use.LockResistance)));
				}
			}
		}
		else if (Use.Has(AC_ITEM_USE_LOCK_RESISTANCE) && Use.LockResistance != 0)
		{
			Out.AddRow(LOCTEXT("RowLockpickBonus", "Lockpick skill bonus"), Use.LockResistance > 0
				? FText::Format(LOCTEXT("PlusValue", "+{0}"), FText::AsNumber(Use.LockResistance)) : FText::AsNumber(Use.LockResistance));
		}
		if (Use.Has(AC_ITEM_USE_STORED_MANA))
		{
			Out.AddRow(LOCTEXT("RowStoredMana", "Stored mana"), FText::AsNumber(Use.StoredMana));
		}
		if (Use.Has(AC_ITEM_USE_EFFICIENCY))
		{
			Out.AddRow(LOCTEXT("RowEfficiency", "Efficiency"), Percent(Use.EfficiencyPercent));
		}
		if (Use.Has(AC_ITEM_USE_DESTROY_CHANCE))
		{
			Out.AddRow(LOCTEXT("RowDestroyChance", "Chance of destruction"), Percent(Use.DestroyPercent));
		}
		if (Use.Has(AC_ITEM_USE_KEYS))
		{
			Out.AddRow(LOCTEXT("RowKeys", "Keys"), FText::AsNumber(Use.Keys));
		}
		AppendRemainingUses(Use, Out);
		// v163: how long it has left, as of the appraisal (retail's "This item expires in" line).
		if (Use.Has(AC_ITEM_USE_LIFESPAN))
		{
			if (Use.RemainingLifespan < 0)
			{
				Out.AddNote(LOCTEXT("Disintegrating", "This item is in the act of disintegrating."), EAcUiTone::Warning);
			}
			else
			{
				Out.AddRow(LOCTEXT("RowExpiresIn", "Expires in"),
					AcItemTooltipText::Duration(static_cast<float>(Use.RemainingLifespan)));
			}
		}
		// ShowCraftsman follows the uses (the bridge leaves it out where retail does).
		if (Use.Has(AC_ITEM_USE_CRAFTSMAN))
		{
			Out.AddNote(FText::Format(LOCTEXT("CreatedBy", "Created by {0}."), FText::FromString(Use.Craftsman)));
		}
		// v164 (#4641): a timed rare's rule (bool 108; retail writes the 3 minutes itself).
		const FAcItemDetailExtras& Extras = Context.Detail->Extras;
		if (Extras.HasItemFlag(AC_ITEM_DETAIL_ITEM_RARE_TIMER))
		{
			Out.AddNote(LOCTEXT("RareTimer", "Using it starts a 3-minute timer: no other timed rare can be used until it ends."),
				EAcUiTone::Normal);
		}
	}

	/**
	 * v107 (#1915): retail's rarer Properties words (Unenchantable, Bonded, Retained, Dyeable, a rare's
	 * number, "Cannot be sold"), a muted note in full detail only. bOutHasMore: there are some, so the
	 * Ctrl hint shows without Ctrl.
	 */
	void AppendProperties(const FContext& Context, FAcUiRichTooltipContent& Out, bool& bOutHasMore)
	{
		const FText Words = AcItemTooltipText::Properties(Context.Detail->Extras, !Context.bRetailExamination);
		const FAcItemExamine& Examine = Context.Detail->Extras.Examine;
		FAcUiRichTooltipContent Lines;
		if (Examine.Has(AC_ITEM_EXAMINE_UNIQUE))
		{
			Lines.AddNote(FText::Format(LOCTEXT("UniqueCount", "You can only carry {0} of these items."),
				FText::AsNumber(Examine.UniqueCount)), EAcUiTone::Muted);
		}
		// #3802: retail's "Cooldown When Used:" (float 167 is the cooldown's length, not time left) and, while the
		// item's shared cooldown group runs, its "Cooldown Remaining:" (ItemExamineUI::ShowSpecialProperties).
		if (Examine.Has(AC_ITEM_EXAMINE_COOLDOWN) && FMath::IsFinite(Examine.CooldownSeconds))
		{
			Lines.AddRow(LOCTEXT("CooldownWhenUsed", "Cooldown when used"), AcItemTooltipText::Duration(Examine.CooldownSeconds),
				EAcUiTone::Muted);
			float RemainingSeconds = 0.0f;
			if (Examine.Has(AC_ITEM_EXAMINE_SHARED_COOLDOWN) && Context.Domain != nullptr &&
				AcItemCooldownTiles::RatioLeft(Context.Domain->GetItemCooldowns(), Examine.SharedCooldown, RemainingSeconds) > 0.0f)
			{
				Lines.AddRow(LOCTEXT("CooldownRemaining", "Cooldown remaining"), AcItemTooltipText::Duration(RemainingSeconds),
					EAcUiTone::Muted);
			}
		}
		if (Examine.Has(AC_ITEM_EXAMINE_CLEAVE) && Examine.CleaveCount > 1)
		{
			Lines.AddNote(FText::Format(LOCTEXT("CleaveCount", "Cleave: {0} enemies in front arc."),
				FText::AsNumber(Examine.CleaveCount)), EAcUiTone::Muted);
		}
		if (!Words.IsEmpty())
		{
			Lines.AddNote(FText::Format(Context.bRetailExamination ? LOCTEXT("RetailPropertiesLine", "Properties: {0}")
				: LOCTEXT("PropertiesLine", "Properties: {0}."), Words), EAcUiTone::Muted);
		}
		if (Context.Detail->Extras.Has(AC_ITEM_DETAIL_EXTRA_IMBUED_EFFECTS) && Context.Detail->Extras.ImbuedEffects != 0)
		{
			Lines.AddNote(LOCTEXT("CannotImbue", "This item cannot be further imbued."), EAcUiTone::Muted);
		}
		if ((Examine.Special & AC_ITEM_EXAMINE_LEFT_TETHER) != 0)
		{
			Lines.AddNote(LOCTEXT("LeftTether", "This item is tethered to the left side."), EAcUiTone::Muted);
		}
		bOutHasMore |= !Lines.IsEmpty();
		if (Context.bFullDetail)
		{
			Out.Lines.Append(Lines.Lines);
		}
	}
}

#undef LOCTEXT_NAMESPACE
