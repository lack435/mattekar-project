#include "AcHoverCardBuilder.h"

#include "AcCantripTier.h"
#include "AcCharacterModel.h"
#include "AcHoverCardFacts.h"
#include "AcInventoryDomain.h"
#include "AcInventoryHelpers.h"
#include "AcItemCooldowns.h"
#include "AcItemExamineLines.h"
#include "AcItemTooltipText.h"
#include "AcMagicModel.h"
#include "AcPaperDollPortrait.h"
#include "AcShellGamepad.h"
#include "AcSpellIconArt.h"
#include "AcUiInventoryModel.h"
#include "Kit/AcUiHoverCard.h"
#include "MattekarPlayerSettings.h"
#include "ac_bridge_protocol.h"

#include "HAL/PlatformTime.h"

#define LOCTEXT_NAMESPACE "MattekarHoverCard"

namespace
{
	constexpr int32 ShieldSkillId = 48;
	constexpr int32 ArcaneLoreSkillId = 14;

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
		WieldHeritage = 12,
	};

	/** DAT icon DIDs for the 8 damage protections in ArmorMods order (Slash..Nether). */
	constexpr int64 ProtectionIconDids[8] = {
		0x060013BC, // Slashing
		0x060013BB, // Piercing
		0x060013B9, // Bludgeoning
		0x06001384, // Cold
		0x06001383, // Fire
		0x060013B8, // Acid
		0x060013BA, // Electric
		0x06006E62, // Nether
	};
}

static EAcUiTone EnchantmentTone(const FAcUiInventoryDetail& Detail, EAcComparableStat Stat)
{
	switch (UAcUiInventoryModel::GetStatEnchantment(Detail, Stat))
	{
	case EAcStatEnchantment::Beneficial: return EAcUiTone::Positive;
	case EAcStatEnchantment::Harmful: return EAcUiTone::Negative;
	default: return EAcUiTone::Normal;
	}
}

static EAcUiTone RequirementTone(bool bKnown, bool bMet)
{
	if (!bKnown)
	{
		return EAcUiTone::Normal;
	}
	return bMet ? EAcUiTone::Positive : EAcUiTone::Negative;
}

static void AddRow(TArray<FAcUiHoverCardRow>& Out, const FText& Label, const FText& Value,
	EAcUiTone Tone = EAcUiTone::Normal, bool bLargeValue = false, UTexture2D* Icon = nullptr)
{
	FAcUiHoverCardRow Row;
	Row.Label = Label;
	Row.Value = Value;
	Row.Tone = Tone;
	Row.bLargeValue = bLargeValue;
	Row.Icon = Icon;
	Out.Add(MoveTemp(Row));
}

static void AddStandaloneRow(TArray<FAcUiHoverCardRow>& Out, const FText& Text, EAcUiTone Tone = EAcUiTone::Normal)
{
	if (Text.IsEmpty())
	{
		return;
	}
	FAcUiHoverCardRow Row;
	Row.Label = Text;
	Row.Tone = Tone;
	Row.bStandalone = true;
	Out.Add(MoveTemp(Row));
}

static void PopulateMainFigures(const AcItemExamineLines::FContext& Context, FAcUiHoverCardData& Card)
{
	const FAcUiInventoryDetail* Detail = Context.Detail;
	if (Detail == nullptr)
	{
		return;
	}
	const FAcItemLines& Lines = Detail->Extras.Lines;
	const FAcItemDetailExtras& Extras = Detail->Extras;
	const bool bEquip = Lines.Has(AC_ITEM_LINES_EQUIP);
	const bool bIsShield = bEquip && (Lines.ValidLocations & AcHoverCardFacts::ShieldLocation) != 0u;

	// Caster spell damage: 2-across framed cells when both vs. Monsters and vs. Players are present.
	if (Extras.Has(AC_ITEM_DETAIL_EXTRA_ELEMENTAL_DAMAGE) && Extras.Has(AC_ITEM_DETAIL_EXTRA_CASTER_DAMAGE_TYPE) &&
		!AcItemTooltipText::IsNoBonus(Extras.ElementalDamage))
	{
		const EAcUiTone Tone = EnchantmentTone(*Detail, EAcComparableStat::ElementalDamage);
		const FText TypeLabel = AcInventoryHelpers::DamageTypeLabel(Extras.CasterDamageType);
		if (Extras.Examine.Has(AC_ITEM_EXAMINE_PLAYER_DAMAGE))
		{
			Card.FigureCellsTitle = TypeLabel.IsEmpty()
				? LOCTEXT("SpellDamageTitle", "Spell Damage")
				: FText::Format(LOCTEXT("SpellDamageTypedTitle", "{0} Spell Damage"), TypeLabel);
			Card.FigureCells.Add({AcItemTooltipText::SmallBonus(Extras.ElementalDamage),
				LOCTEXT("VsMonsters", "vs. Monsters"), Tone});
			Card.FigureCells.Add({AcItemTooltipText::SmallBonus(Extras.Examine.PlayerDamage),
				LOCTEXT("VsPlayers", "vs. Players"), Tone});
		}
		else
		{
			FText Bonus = AcItemTooltipText::SmallBonus(Extras.ElementalDamage);
			if (!TypeLabel.IsEmpty())
			{
				FString Lower = TypeLabel.ToString();
				Lower[0] = FChar::ToLower(Lower[0]);
				Bonus = FText::Format(LOCTEXT("BonusWithType", "{0} {1}"), Bonus, FText::FromString(Lower));
			}
			AddRow(Card.MainFigures, LOCTEXT("LabelSpellDamage", "Spell Damage"), Bonus, Tone, true);
		}
	}

	// Shield level.
	if (bIsShield)
	{
		const TOptional<FAcItemDetailExtras::FShieldAppraisal>& ShieldAppraisal = Extras.ShieldAppraisal;
		const bool bHasLevel = ShieldAppraisal ? ShieldAppraisal->Level.IsSet()
			: AcHoverCardFacts::IsStatPresent(*Detail, EAcComparableStat::ArmorLevel);
		if (bHasLevel)
		{
			const int32 ShieldLevel = ShieldAppraisal ? ShieldAppraisal->Level.GetValue() : Detail->ArmorLevel;
			AddRow(Card.MainFigures, LOCTEXT("LabelBaseShield", "Base Shield Level"), FText::AsNumber(ShieldLevel),
				EnchantmentTone(*Detail, EAcComparableStat::ArmorLevel), true);
			FAcCharacterSkillValue ShieldSkill;
			if (Context.Character != nullptr && Context.Character->FindSkill(ShieldSkillId, ShieldSkill))
			{
				const int32 Skill = ShieldSkill.AdvancementClass == EAcCharacterAdvancementClass::Specialized
					? ShieldSkill.EffectiveValue : ShieldSkill.EffectiveValue / 2;
				AddRow(Card.MainFigures, LOCTEXT("LabelEffShield", "Effective Shield"),
					FText::AsNumber(FMath::Min(Skill, ShieldLevel)));
			}
		}
		else if (ShieldAppraisal && !ShieldAppraisal->UnknownText.IsEmpty())
		{
			AddStandaloneRow(Card.MainFigures, FText::FromString(ShieldAppraisal->UnknownText), EAcUiTone::Muted);
		}
		else
		{
			AddRow(Card.MainFigures, LOCTEXT("LabelShieldLevel", "Shield Level"),
				LOCTEXT("UnknownWord", "Unknown"), EAcUiTone::Muted);
		}
	}
	else if (AcHoverCardFacts::IsStatPresent(*Detail, EAcComparableStat::ArmorLevel) && Detail->ArmorLevel > 0)
	{
		AddRow(Card.MainFigures, LOCTEXT("LabelArmorLevel", "Armor Level"), FText::AsNumber(Detail->ArmorLevel),
			EnchantmentTone(*Detail, EAcComparableStat::ArmorLevel), true);
	}

	// Weapon damage and modifiers.
	if (AcHoverCardFacts::IsStatPresent(*Detail, EAcComparableStat::WeaponDamage))
	{
		const FText DamageTypes = AcHoverCardFacts::DamageTypeLine(Detail->DamageType);
		const bool bLauncher = bEquip && (Lines.ValidLocations & AcHoverCardFacts::MissileWeaponLocation) != 0u && Lines.AmmoType != 0;
		EAcUiTone DamageTone = EnchantmentTone(*Detail, EAcComparableStat::WeaponDamage);
		if (DamageTone == EAcUiTone::Normal)
		{
			DamageTone = EnchantmentTone(*Detail, EAcComparableStat::DamageVariance);
		}
		if (bLauncher && Detail->WeaponDamage >= 0)
		{
			AddRow(Card.MainFigures, LOCTEXT("LabelDamageBonus", "Damage Bonus"),
				AcItemTooltipText::DamageRange(Detail->WeaponDamage, Detail->DamageVariance, true), DamageTone, true);
		}
		else if (Detail->WeaponDamage > 0)
		{
			// The range as the game writes it ("20.9 - 38"), its damage types on a muted line under it (#8827).
			AddRow(Card.MainFigures, LOCTEXT("LabelDamage", "Damage"),
				AcItemTooltipText::DamageRange(Detail->WeaponDamage, Detail->DamageVariance, true), DamageTone, true);
			Card.MainFigures.Last().SubValue = DamageTypes;
		}
		if (Lines.Has(AC_ITEM_LINES_ELEMENTAL_BONUS))
		{
			// A launcher's bonus is in its own damage types; a weapon whose Damage row named them says them once.
			const bool bTypesShown = !Card.MainFigures.IsEmpty() && !Card.MainFigures.Last().SubValue.IsEmpty();
			AddRow(Card.MainFigures, LOCTEXT("LabelElementalBonus", "Elemental Bonus"),
				FText::Format(LOCTEXT("PlusNumber", "+{0}"), FText::AsNumber(Lines.ElementalDamageBonus)));
			if (!bTypesShown)
			{
				Card.MainFigures.Last().SubValue = DamageTypes;
			}
		}
		if (Detail->DamageMod > 0.0f && !AcItemTooltipText::IsNoBonus(Detail->DamageMod))
		{
			AddRow(Card.MainFigures, LOCTEXT("LabelDamageMod", "Damage Modifier"),
				AcItemTooltipText::Bonus(Detail->DamageMod), EnchantmentTone(*Detail, EAcComparableStat::DamageMod));
		}
		if (Detail->WeaponTime > 0)
		{
			AddRow(Card.MainFigures, LOCTEXT("LabelSpeed", "Speed"),
				AcItemTooltipText::Speed(Detail->WeaponTime, false),
				EnchantmentTone(*Detail, EAcComparableStat::WeaponTime));
		}
		if (Lines.Has(AC_ITEM_LINES_RANGE))
		{
			const FText Yards = FText::Format(LOCTEXT("YardsFmt", "{0} yds"),
				FText::AsNumber(AcItemTooltipText::MissileRangeYards(Lines.MaxVelocity)));
			AddRow(Card.MainFigures, LOCTEXT("LabelRange", "Range"), Lines.bVelocityEstimated
				? FText::Format(LOCTEXT("RangeEstFmt", "{0} (Str 100)"), Yards) : Yards);
		}
		if (Detail->WeaponOffense > 0.0f && !AcItemTooltipText::IsNoBonus(Detail->WeaponOffense))
		{
			AddRow(Card.MainFigures, LOCTEXT("LabelAttackBonus", "Attack Skill"),
				AcItemTooltipText::Bonus(Detail->WeaponOffense),
				EnchantmentTone(*Detail, EAcComparableStat::WeaponOffense));
		}
	}

	// Defense and Mana Conversion bonuses.
	if (AcHoverCardFacts::IsStatPresent(*Detail, EAcComparableStat::WeaponDefense) && Detail->WeaponDefense > 0.0f &&
		!AcItemTooltipText::IsNoBonus(Detail->WeaponDefense))
	{
		AddRow(Card.MainFigures, LOCTEXT("LabelMeleeDef", "Melee Defense"),
			AcItemTooltipText::SmallBonus(Detail->WeaponDefense),
			EnchantmentTone(*Detail, EAcComparableStat::WeaponDefense));
	}
	if (Extras.Has(AC_ITEM_DETAIL_EXTRA_MISSILE_DEFENSE) && !AcItemTooltipText::IsNoBonus(Extras.MissileDefense))
	{
		AddRow(Card.MainFigures, LOCTEXT("LabelMissileDef", "Missile Defense"),
			AcItemTooltipText::SmallBonus(Extras.MissileDefense));
	}
	if (Extras.Has(AC_ITEM_DETAIL_EXTRA_MAGIC_DEFENSE) && !AcItemTooltipText::IsNoBonus(Extras.MagicDefense))
	{
		AddRow(Card.MainFigures, LOCTEXT("LabelMagicDef", "Magic Defense"),
			AcItemTooltipText::SmallBonus(Extras.MagicDefense));
	}
	if (Extras.Has(AC_ITEM_DETAIL_EXTRA_MANA_CONVERSION) && !AcItemTooltipText::IsNoBonus(1.0 + Extras.ManaConversion))
	{
		AddRow(Card.MainFigures, LOCTEXT("LabelManaConv", "Mana Conversion"),
			AcItemTooltipText::Bonus(1.0 + Extras.ManaConversion),
			EnchantmentTone(*Detail, EAcComparableStat::ManaConversion));
	}
}

static void PopulateProtections(const AcItemExamineLines::FContext& Context,
	TFunctionRef<UTexture2D*(int64 Did, bool bRequired)> ResolveIcon, FAcUiHoverCardData& Card)
{
	const FAcUiInventoryDetail* DetailPtr = Context.Detail;
	if (DetailPtr == nullptr || !AcHoverCardFacts::IsStatPresent(*DetailPtr, EAcComparableStat::ArmorLevel) || DetailPtr->ArmorLevel <= 0 ||
		!AcHoverCardFacts::IsStatPresent(*DetailPtr, EAcComparableStat::ArmorMod0))
	{
		return;
	}
	const FAcUiInventoryDetail& Detail = *DetailPtr;
	// ArmorMods order: 0 Slash, 1 Pierce, 2 Bludgeon, 3 Cold, 4 Fire, 5 Acid, 6 Electric, 7 Nether.
	for (int32 Index = 0; Index < 8; ++Index)
	{
		const float Modifier = Detail.ArmorMods[Index];
		const EAcComparableStat Stat = static_cast<EAcComparableStat>(
			static_cast<int32>(EAcComparableStat::ArmorMod0) + Index);
		const bool bHarmful = Modifier < -0.0002f;
		const bool bNone = !bHarmful && Modifier <= 0.0002f;
		EAcUiTone WordTone = EAcUiTone::Normal;
		if (bHarmful || (!bNone && Modifier < 0.8f))
		{
			WordTone = EAcUiTone::Negative;
		}
		else if (Modifier >= 1.2f)
		{
			WordTone = EAcUiTone::Positive;
		}
		FAcUiHoverCardProtection Prot;
		Prot.Icon = Context.Domain != nullptr
			? Context.Domain->ResolveSpellIcon(static_cast<uint32>(ProtectionIconDids[Index]), false)
			: ResolveIcon(ProtectionIconDids[Index], false);
		Prot.DamageName = AcItemExamineLines::ProtectionLabel(Index);
		Prot.RatingWord = AcItemTooltipText::ProtectionWord(Modifier, true);
		Prot.WordTone = WordTone;
		const double Effective = static_cast<double>(Detail.ArmorLevel) * static_cast<double>(Modifier);
		Prot.ValueText = FText::AsNumber(FMath::RoundToInt32(Effective));
		Prot.ValueTone = bHarmful ? EAcUiTone::Negative : EnchantmentTone(Detail, Stat);
		Card.Protections.Add(MoveTemp(Prot));
	}
}

static void PopulateRatings(const FAcUiInventoryDetail& Detail, FAcUiHoverCardData& Card)
{
	const FAcItemDetailExtras& Extras = Detail.Extras;
	struct FRatingDef
	{
		int32 Index;
		FText Label;
	};
	static const FRatingDef Defs[] = {
		{AC_ITEM_DETAIL_RATING_DAMAGE, LOCTEXT("RatDmg", "Dmg")},
		{AC_ITEM_DETAIL_RATING_DAMAGE_RESIST, LOCTEXT("RatDmgRes", "Dmg Res")},
		{AC_ITEM_DETAIL_RATING_CRIT, LOCTEXT("RatCrit", "Crit")},
		{AC_ITEM_DETAIL_RATING_CRIT_DAMAGE, LOCTEXT("RatCritDmg", "Crit Dmg")},
		{AC_ITEM_DETAIL_RATING_CRIT_RESIST, LOCTEXT("RatCritRes", "Crit Resist")},
		{AC_ITEM_DETAIL_RATING_CRIT_DAMAGE_RESIST, LOCTEXT("RatCdr", "CDR")},
		{AC_ITEM_DETAIL_RATING_HEAL_BOOST, LOCTEXT("RatHealBoost", "Heal Boost")},
		{AC_ITEM_DETAIL_RATING_NETHER_RESIST, LOCTEXT("RatNetherRes", "Nether Res")},
		{AC_ITEM_DETAIL_RATING_LIFE_RESIST, LOCTEXT("RatLifeRes", "Life Resist")},
		{AC_ITEM_DETAIL_RATING_VITALITY, LOCTEXT("RatVitality", "Vitality")},
		{AC_ITEM_DETAIL_RATING_OVERPOWER, LOCTEXT("RatOverpower", "Overpower")},
		{AC_ITEM_DETAIL_RATING_OVERPOWER_REDUCTION, LOCTEXT("RatOpRed", "OP Red")},
		{AC_ITEM_DETAIL_RATING_PK_DAMAGE, LOCTEXT("RatPkDmg", "PK Dmg")},
		{AC_ITEM_DETAIL_RATING_PK_DAMAGE_RESIST, LOCTEXT("RatPkRes", "PK Res")},
	};
	for (const FRatingDef& Def : Defs)
	{
		if (Extras.HasRating(Def.Index) && Extras.Ratings[Def.Index] > 0)
		{
			Card.Ratings.Add({FText::AsNumber(Extras.Ratings[Def.Index]), Def.Label, EAcUiTone::Normal});
		}
	}
}

static void PopulatePropertiesAndTags(const AcItemExamineLines::FContext& Context, FAcUiHoverCardData& Card)
{
	const FAcUiInventoryDetail* Detail = Context.Detail;
	if (Detail == nullptr)
	{
		return;
	}
	const FAcItemDetailExtras& Extras = Detail->Extras;
	const FAcItemExamine& Examine = Extras.Examine;
	const FAcItemLines& Lines = Extras.Lines;
	const FAcItemUse& Use = Extras.Use;

	// Properties section.
	if (Extras.Has(AC_ITEM_DETAIL_EXTRA_IMBUED_EFFECTS) && Extras.ImbuedEffects != 0)
	{
		const FText Imbues = AcItemTooltipText::ImbueWords(Extras.ImbuedEffects);
		if (!Imbues.IsEmpty())
		{
			AddRow(Card.Properties, LOCTEXT("PropImbue", "Imbue"), Imbues);
		}
	}
	if (Examine.Has(AC_ITEM_EXAMINE_SLAYER) && !Examine.Slayer.IsEmpty())
	{
		AddRow(Card.Properties, LOCTEXT("PropSlayer", "Slayer"), FText::FromString(Examine.Slayer));
	}
	{
		TArray<FText> SpecialProps;
		if ((Examine.Special & AC_ITEM_EXAMINE_MULTI_STRIKE) != 0)
		{
			SpecialProps.Add(LOCTEXT("PropMultiStrike", "Multi-Strike"));
		}
		if ((Examine.Special & AC_ITEM_EXAMINE_MAGIC_ABSORBING) != 0)
		{
			SpecialProps.Add(LOCTEXT("PropMagicAbsorbing", "Magic Absorbing"));
		}
		if ((Examine.Special & AC_ITEM_EXAMINE_CRUSHING_BLOW) != 0)
		{
			SpecialProps.Add(LOCTEXT("PropCrushingBlow", "Crushing Blow"));
		}
		if ((Examine.Special & AC_ITEM_EXAMINE_BITING_STRIKE) != 0)
		{
			SpecialProps.Add(LOCTEXT("PropBitingStrike", "Biting Strike"));
		}
		if ((Examine.Special & AC_ITEM_EXAMINE_ARMOR_CLEAVING) != 0)
		{
			SpecialProps.Add(LOCTEXT("PropArmorCleaving", "Armor Cleaving"));
		}
		if ((Examine.Special & AC_ITEM_EXAMINE_RESISTANCE_CLEAVING) != 0)
		{
			SpecialProps.Add(FText::Format(LOCTEXT("PropResistCleaving", "Resistance Cleaving: {0}"),
				AcInventoryHelpers::DamageTypeLabel(Examine.ResistanceType)));
		}
		if ((Examine.Special & AC_ITEM_EXAMINE_CAST_ON_STRIKE) != 0)
		{
			SpecialProps.Add(LOCTEXT("PropCastOnStrike", "Cast on Strike"));
		}
		if (!SpecialProps.IsEmpty())
		{
			AddStandaloneRow(Card.Properties, FText::Join(LOCTEXT("SpecialPropSep", ", "), SpecialProps));
		}
	}
	if (Extras.Has(AC_ITEM_DETAIL_EXTRA_ITEM_LEVEL) && Extras.ItemMaxLevel > 0)
	{
		AddRow(Card.Properties, LOCTEXT("PropItemLevel", "Item Level"),
			FText::Format(LOCTEXT("RatioFmt", "{0} / {1}"),
				FText::AsNumber(Extras.ItemLevel), FText::AsNumber(Extras.ItemMaxLevel)));
		if (Examine.Has(AC_ITEM_EXAMINE_XP))
		{
			AddRow(Card.Properties, LOCTEXT("PropItemXp", "Item XP"),
				FText::Format(LOCTEXT("RatioFmt", "{0} / {1}"),
					FText::AsNumber(Examine.TotalExperience), FText::AsNumber(Examine.NextLevelExperience)));
		}
	}
	if (Lines.Has(AC_ITEM_LINES_CLOAK))
	{
		AddStandaloneRow(Card.Properties, LOCTEXT("PropCloak", "Chance to reduce incoming attack by 200 damage."));
	}
	if (Examine.Has(AC_ITEM_EXAMINE_CLEAVE) && Examine.CleaveCount > 1)
	{
		AddRow(Card.Properties, LOCTEXT("PropCleave", "Cleave"),
			FText::Format(LOCTEXT("CleaveVal", "{0} enemies in front arc"), FText::AsNumber(Examine.CleaveCount)));
	}
	if (Examine.Has(AC_ITEM_EXAMINE_UNIQUE))
	{
		AddRow(Card.Properties, LOCTEXT("PropUnique", "Carry Limit"), FText::AsNumber(Examine.UniqueCount));
	}
	if (Lines.Has(AC_ITEM_LINES_SALVAGED) && Lines.SalvagedCount > 0)
	{
		AddRow(Card.Properties, LOCTEXT("PropSalvaged", "Salvaged From"),
			FText::Format(LOCTEXT("SalvagedItems", "{0} {0}|plural(one=item,other=items)"), Lines.SalvagedCount));
	}
	const bool bEquip = Lines.Has(AC_ITEM_LINES_EQUIP);
	if (bEquip && (Lines.ValidLocations & AcHoverCardFacts::MissileWeaponLocation) != 0u)
	{
		const FText Ammo = Lines.AmmoType == 1 ? LOCTEXT("AmmoArrows", "Arrows")
			: Lines.AmmoType == 2 ? LOCTEXT("AmmoQuarrels", "Quarrels")
			: Lines.AmmoType == 4 ? LOCTEXT("AmmoDarts", "Atlatl Darts") : FText::GetEmpty();
		if (!Ammo.IsEmpty())
		{
			AddRow(Card.Properties, LOCTEXT("PropUsesAmmo", "Ammunition"), Ammo);
		}
	}
	else if (bEquip && (Lines.ValidLocations & AcHoverCardFacts::MissileAmmoLocation) != 0u)
	{
		const FText Launcher = Lines.AmmoType == 1 ? LOCTEXT("LaunchBows", "Bows")
			: Lines.AmmoType == 2 ? LOCTEXT("LaunchCrossbows", "Crossbows")
			: Lines.AmmoType == 4 ? LOCTEXT("LaunchAtlatls", "Atlatls") : FText::GetEmpty();
		if (!Launcher.IsEmpty())
		{
			AddRow(Card.Properties, LOCTEXT("PropUsedBy", "Used By"), Launcher);
		}
	}
	if (Use.Has(AC_ITEM_USE_DESTINATION) && !Use.Destination.IsEmpty())
	{
		AddRow(Card.Properties, LOCTEXT("PropDestination", "Destination"), FText::FromString(Use.Destination));
	}
	if (Use.Has(AC_ITEM_USE_BOOST))
	{
		const bool bRestores = Use.BoostValue >= 0;
		const FText Amount = FText::AsNumber(bRestores ? static_cast<int64>(Use.BoostValue) : -static_cast<int64>(Use.BoostValue));
		FText Line;
		switch (Use.BoosterVital)
		{
		case 2:
			Line = bRestores ? FText::Format(LOCTEXT("RestoresHealth", "Restores {0} Health when used."), Amount)
				: FText::Format(LOCTEXT("DepletesHealth", "Depletes {0} Health when used."), Amount);
			break;
		case 4:
			Line = bRestores ? FText::Format(LOCTEXT("RestoresStamina", "Restores {0} Stamina when consumed."), Amount)
				: FText::Format(LOCTEXT("DepletesStamina", "Depletes {0} Stamina when consumed."), Amount);
			break;
		case 6:
			Line = bRestores ? FText::Format(LOCTEXT("RestoresMana", "Restores {0} Mana when used."), Amount)
				: FText::Format(LOCTEXT("DepletesMana", "Depletes {0} Mana when used."), Amount);
			break;
		default:
			break;
		}
		if (!Line.IsEmpty())
		{
			AddStandaloneRow(Card.Properties, Line, bRestores ? EAcUiTone::Positive : EAcUiTone::Negative);
		}
	}
	if (Use.Has(AC_ITEM_USE_HEALING_BONUS))
	{
		AddRow(Card.Properties, LOCTEXT("PropHealBonus", "Healing Skill Bonus"), FText::AsNumber(Use.BoostValue));
	}
	if (Use.Has(AC_ITEM_USE_RESTORATION))
	{
		AddRow(Card.Properties, LOCTEXT("PropRestBonus", "Restoration Bonus"),
			FText::Format(LOCTEXT("PctFmt", "{0}%"), FText::AsNumber(Use.RestorationPercent)));
	}
	if (Use.Has(AC_ITEM_USE_CAPACITY))
	{
		const int32 Items = Use.ItemsCapacity;
		const int32 Containers = Use.ContainersCapacity;
		if (Items > 0 || Containers > 0)
		{
			AddRow(Card.Properties, LOCTEXT("PropCapacity", "Capacity"), Items > 0 && Containers > 0
				? FText::Format(LOCTEXT("CapBoth", "{0} {0}|plural(one=item,other=items), {1} {1}|plural(one=pack,other=packs)"),
					Items, Containers)
				: Items > 0 ? FText::Format(LOCTEXT("CapItems", "{0} {0}|plural(one=item,other=items)"), Items)
				: FText::Format(LOCTEXT("CapPacks", "{0} {0}|plural(one=pack,other=packs)"), Containers));
		}
	}
	if (Use.Has(AC_ITEM_USE_PAGES))
	{
		AddRow(Card.Properties, LOCTEXT("PropPages", "Pages"),
			FText::Format(LOCTEXT("PagesFmt", "{0} of {1}"), FText::AsNumber(Use.PagesUsed), FText::AsNumber(Use.PagesMax)));
	}
	if (Use.Has(AC_ITEM_USE_LOCK))
	{
		AddRow(Card.Properties, LOCTEXT("PropLock", "Lock"),
			Use.Locked != 0 ? LOCTEXT("ValLocked", "Locked") : LOCTEXT("ValUnlocked", "Unlocked"));
	}
	else if (Use.Has(AC_ITEM_USE_LOCK_RESISTANCE) && Use.LockResistance != 0)
	{
		AddRow(Card.Properties, LOCTEXT("PropLockpick", "Lockpick Bonus"), Use.LockResistance > 0
			? FText::Format(LOCTEXT("PlusNumber", "+{0}"), FText::AsNumber(Use.LockResistance))
			: FText::AsNumber(Use.LockResistance));
	}
	if (Use.Has(AC_ITEM_USE_STORED_MANA))
	{
		AddRow(Card.Properties, LOCTEXT("PropStoredMana", "Stored Mana"), FText::AsNumber(Use.StoredMana));
	}
	if (Use.Has(AC_ITEM_USE_EFFICIENCY))
	{
		AddRow(Card.Properties, LOCTEXT("PropEfficiency", "Efficiency"),
			FText::Format(LOCTEXT("PctFmt", "{0}%"), FText::AsNumber(Use.EfficiencyPercent)));
	}
	if (Use.Has(AC_ITEM_USE_DESTROY_CHANCE))
	{
		AddRow(Card.Properties, LOCTEXT("PropDestroy", "Destruction Chance"),
			FText::Format(LOCTEXT("PctFmt", "{0}%"), FText::AsNumber(Use.DestroyPercent)));
	}
	if (Use.Has(AC_ITEM_USE_KEYS))
	{
		AddRow(Card.Properties, LOCTEXT("PropKeys", "Keys"), FText::AsNumber(Use.Keys));
	}
	if (Use.Has(AC_ITEM_USE_UNLIMITED))
	{
		AddRow(Card.Properties, LOCTEXT("PropUses", "Uses Remaining"), LOCTEXT("ValUnlimited", "Unlimited"));
	}
	else if (Use.Has(AC_ITEM_USE_STRUCTURE))
	{
		AddRow(Card.Properties, LOCTEXT("PropUses", "Uses Remaining"), FText::AsNumber(Use.Structure));
	}
	if (Use.Has(AC_ITEM_USE_LIFESPAN))
	{
		if (Use.RemainingLifespan < 0)
		{
			AddStandaloneRow(Card.Properties, LOCTEXT("PropDisintegrating", "Disintegrating"), EAcUiTone::Warning);
		}
		else
		{
			AddRow(Card.Properties, LOCTEXT("PropExpires", "Expires In"),
				AcItemTooltipText::Duration(static_cast<float>(Use.RemainingLifespan)));
		}
	}
	if (Extras.HasItemFlag(AC_ITEM_DETAIL_ITEM_RARE_TIMER))
	{
		AddStandaloneRow(Card.Properties, LOCTEXT("PropRareTimer", "3-minute shared rare cooldown on use."));
	}

	// Tags section: small gold plates.
	if (Extras.Has(AC_ITEM_DETAIL_EXTRA_ATTUNED) && Extras.Attuned >= 1 && Extras.Attuned <= 2)
	{
		Card.Tags.Add(LOCTEXT("TagAttuned", "Attuned"));
	}
	if (Extras.Has(AC_ITEM_DETAIL_EXTRA_BONDED))
	{
		switch (Extras.Bonded)
		{
		case 1: Card.Tags.Add(LOCTEXT("TagBonded", "Bonded")); break;
		case -1: Card.Tags.Add(LOCTEXT("TagDropped", "Dropped on Death")); break;
		case -2: Card.Tags.Add(LOCTEXT("TagDestroyed", "Destroyed on Death")); break;
		default: break;
		}
	}
	if (Extras.Has(AC_ITEM_DETAIL_EXTRA_IMBUED_EFFECTS) && Extras.ImbuedEffects != 0)
	{
		Card.Tags.Add(LOCTEXT("TagImbued", "Imbued"));
	}
	const int32 Tinkers = AcHoverCardFacts::DetailValueOr(*Detail, AC_ITEM_DETAIL_VALUE_TINKER_COUNT, 0);
	if (Tinkers > 0)
	{
		Card.Tags.Add(FText::Format(LOCTEXT("TagTinkered", "Tinkered: {0}"), FText::AsNumber(Tinkers)));
	}
	if (Use.Has(AC_ITEM_USE_CRAFTSMAN) && !Use.Craftsman.IsEmpty())
	{
		Card.Tags.Add(FText::Format(LOCTEXT("TagCraftedBy", "Crafted by {0}"), FText::FromString(Use.Craftsman)));
	}
	if (Detail->HasValue(AC_ITEM_DETAIL_VALUE_EQUIPMENT_SET))
	{
		const FText Set = AcItemTooltipText::SetName(Detail->Values[AC_ITEM_DETAIL_VALUE_EQUIPMENT_SET]);
		if (!Set.IsEmpty())
		{
			Card.Tags.Add(FText::Format(LOCTEXT("TagSet", "Set: {0}"), Set));
		}
	}
	if (Extras.HasItemFlag(AC_ITEM_DETAIL_ITEM_IVORYABLE))
	{
		Card.Tags.Add(LOCTEXT("TagIvoryable", "Ivoryable"));
	}
	if (Extras.HasItemFlag(AC_ITEM_DETAIL_ITEM_DYEABLE))
	{
		Card.Tags.Add(LOCTEXT("TagDyeable", "Dyeable"));
	}
	if (Extras.HasItemFlag(AC_ITEM_DETAIL_ITEM_RETAINED))
	{
		Card.Tags.Add(LOCTEXT("TagRetained", "Retained"));
	}
	if (Extras.HasItemFlag(AC_ITEM_DETAIL_ITEM_UNENCHANTABLE))
	{
		Card.Tags.Add(LOCTEXT("TagUnenchantable", "Unenchantable"));
	}
	if (Extras.Has(AC_ITEM_DETAIL_EXTRA_RARE_ID) && Extras.RareId > 0)
	{
		Card.Tags.Add(FText::Format(LOCTEXT("TagRare", "Rare #{0}"), FText::AsNumber(Extras.RareId)));
	}
	if (Extras.HasItemFlag(AC_ITEM_DETAIL_ITEM_CANNOT_BE_SOLD))
	{
		Card.Tags.Add(LOCTEXT("TagCannotSell", "Cannot Be Sold"));
	}
	const int32 Gems = AcHoverCardFacts::DetailValueOr(*Detail, AC_ITEM_DETAIL_VALUE_GEM_COUNT, 0);
	if (Gems > 0)
	{
		const FText GemType = AcItemTooltipText::MaterialName(AcHoverCardFacts::DetailValueOr(*Detail, AC_ITEM_DETAIL_VALUE_GEM_TYPE, 0));
		Card.Tags.Add(GemType.IsEmpty()
			? FText::Format(LOCTEXT("TagGems", "Gems: {0}"), FText::AsNumber(Gems))
			: FText::Format(LOCTEXT("TagGemsTyped", "Gems: {0} {1}"), FText::AsNumber(Gems), GemType));
	}
	if ((Examine.Special & AC_ITEM_EXAMINE_LEFT_TETHER) != 0)
	{
		Card.Tags.Add(LOCTEXT("TagLeftTether", "Left-tethered"));
	}
}

static void PopulateSpellsAndEnchantments(const AcItemExamineLines::FContext& Context, FAcUiHoverCardData& Card)
{
	const FAcUiInventoryDetail* Detail = Context.Detail;
	if (Detail == nullptr)
	{
		return;
	}
	if (Detail->HasValue(AC_ITEM_DETAIL_VALUE_SPELLCRAFT))
	{
		Card.SpellcraftText = FText::Format(LOCTEXT("SpellcraftFmt", "Spellcraft {0}"),
			FText::AsNumber(Detail->Values[AC_ITEM_DETAIL_VALUE_SPELLCRAFT]));
	}
	const bool bCastOnUse = Detail->HasValue(AC_ITEM_DETAIL_VALUE_ITEM_MANA_COST) &&
		Detail->Values[AC_ITEM_DETAIL_VALUE_ITEM_MANA_COST] > 0 &&
		(!Detail->HasValue(AC_ITEM_DETAIL_VALUE_MANA_RATE_SECONDS) ||
			Detail->Values[AC_ITEM_DETAIL_VALUE_MANA_RATE_SECONDS] <= 0);
	const bool bTruncated = (Detail->Flags & AC_ITEM_DETAIL_FLAG_SPELLS_TRUNCATED) != 0;
	int32 OwnCount = 0;
	int32 EnchantmentCount = 0;
	bool bAnyHarmfulEnchantment = false;
	TArray<FText> EnchantmentNames;

	if (Detail->MagicState == static_cast<int32>(AC_ITEM_DETAIL_FAILED))
	{
		Card.SpellsMoreNote = LOCTEXT("SpellsFailed", "Its spells could not be read.");
	}
	else if (Detail->MagicState == static_cast<int32>(AC_ITEM_DETAIL_KNOWN))
	{
		for (const int64 Listed : Detail->Spells)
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
			const FText Name = Status.Spell != nullptr && !Status.Spell->Name.IsEmpty()
				? FText::FromString(Status.Spell->Name) : LOCTEXT("UnknownSpell", "Unknown spell");
			if (!Status.bEnchantment)
			{
				++OwnCount;
				if (OwnCount > AcItemExamineLines::MaxSpellRows)
				{
					continue;
				}
				FAcUiHoverCardSpellRow Row;
				Row.Name = Name;
				Row.bNameMuted = Status.Spell == nullptr;
				if (Context.Domain != nullptr && Status.Spell != nullptr && Status.Spell->IconId != 0)
				{
					UMaterialInterface* Rim = nullptr;
					Row.Icon = Context.Domain->ResolveSpellIcon(static_cast<uint32>(Status.Spell->IconId),
						AcSpellIconArt::IsReversed(static_cast<uint32>(Status.Spell->Bitfield)), &Rim);
					Row.IconRim = Rim;
				}
				if (Status.Spell != nullptr)
				{
					// #8750: the card a Shift-held item card shows beside this row.
					FAcUiItemArt SpellHead;
					SpellHead.Base = Row.Icon;
					SpellHead.EffectMaterial = Row.IconRim;
					SpellHead.EffectScale = Row.IconRim != nullptr ? AcSpellIconArt::ReversedRimScale : 1.0f;
					Row.SpellCard = AcHoverCardBuilder::BuildSpellCard(*Status.Spell, SpellHead).HoverCard;
				}
				if (bCastOnUse)
				{
					Row.RightNote = LOCTEXT("CastOnUse", "cast on use");
				}
				else if (Status.Activity == EAcItemSpellActivity::Active)
				{
					Row.RightNote = LOCTEXT("SpellActive", "active");
				}
				Card.Spells.Add(MoveTemp(Row));
				continue;
			}
			++EnchantmentCount;
			bool bHarmful = Status.Spell != nullptr && !Status.Spell->bHelpful;
			if (Context.Magic != nullptr)
			{
				for (const FAcMagicEffectValue* Effect : Context.Magic->FindEffects(Status.SpellId))
				{
					bHarmful |= Effect->Classification == EAcMagicEffectClassification::Harmful;
				}
			}
			bAnyHarmfulEnchantment |= bHarmful;
			EnchantmentNames.Add(Name);
			// #8750: the Enchantments side window's entry. The game's description stands in for a short effect line:
			// this client has no table of them (hover_descriptions.md allows the description, cut to two lines).
			FAcUiHoverCardEnchantment& Entry = Card.Enchantments.AddDefaulted_GetRef();
			Entry.Name = Name;
			if (Status.Spell != nullptr && !Status.Spell->Description.IsEmpty())
			{
				Entry.EffectLine = FText::FromString(Status.Spell->Description.TrimStartAndEnd());
			}
		}
	}
	if (OwnCount > AcItemExamineLines::MaxSpellRows)
	{
		Card.SpellsMoreNote = bTruncated
			? LOCTEXT("SpellsMoreTrunc", "and more than can be listed")
			: FText::Format(LOCTEXT("SpellsMoreCount", "and {0} more"),
				FText::AsNumber(OwnCount - AcItemExamineLines::MaxSpellRows));
	}
	else if (bTruncated && (OwnCount > 0 || EnchantmentCount == 0))
	{
		Card.SpellsMoreNote = LOCTEXT("SpellsListIncomplete", "Some spells or enchantments are not listed.");
	}
	if (Detail->HasValue(AC_ITEM_DETAIL_VALUE_CURRENT_MANA))
	{
		Card.bHasMana = true;
		Card.CurrentMana = Detail->Values[AC_ITEM_DETAIL_VALUE_CURRENT_MANA];
		Card.MaxMana = Detail->HasValue(AC_ITEM_DETAIL_VALUE_MAXIMUM_MANA)
			? Detail->Values[AC_ITEM_DETAIL_VALUE_MAXIMUM_MANA] : Card.CurrentMana;
		Card.ManaValueText = Detail->HasValue(AC_ITEM_DETAIL_VALUE_MAXIMUM_MANA)
			? FText::Format(LOCTEXT("ManaRatio", "{0} / {1}"),
				FText::AsNumber(Card.CurrentMana), FText::AsNumber(Card.MaxMana))
			: FText::AsNumber(Card.CurrentMana);
		if (Card.CurrentMana <= 0 && Context.Item.bWielded && OwnCount > 0)
		{
			Card.ManaWarning = LOCTEXT("OutOfMana", "Out of mana: its spells have stopped.");
		}
	}
	if (Detail->HasValue(AC_ITEM_DETAIL_VALUE_MANA_RATE_SECONDS) && Detail->Values[AC_ITEM_DETAIL_VALUE_MANA_RATE_SECONDS] > 0)
	{
		Card.ManaCostLine = AcItemTooltipText::ManaCostPerSeconds(Detail->Values[AC_ITEM_DETAIL_VALUE_MANA_RATE_SECONDS]);
	}
	else if (Detail->HasValue(AC_ITEM_DETAIL_VALUE_ITEM_MANA_COST) && Detail->Values[AC_ITEM_DETAIL_VALUE_ITEM_MANA_COST] > 0)
	{
		Card.ManaCostLine = FText::Format(LOCTEXT("ManaCostPts", "{0} mana per use"),
			FText::AsNumber(Detail->Values[AC_ITEM_DETAIL_VALUE_ITEM_MANA_COST]));
	}
	const FAcItemExamine& Examine = Detail->Extras.Examine;
	if (Examine.Has(AC_ITEM_EXAMINE_COOLDOWN) && FMath::IsFinite(Examine.CooldownSeconds))
	{
		float RemainingSeconds = 0.0f;
		if (Examine.Has(AC_ITEM_EXAMINE_SHARED_COOLDOWN) && Context.Domain != nullptr &&
			AcItemCooldownTiles::RatioLeft(Context.Domain->GetItemCooldowns(), Examine.SharedCooldown, RemainingSeconds) > 0.0f)
		{
			Card.CooldownLine = FText::Format(LOCTEXT("CooldownWithRem", "Cooldown {0} ({1} left)"),
				AcItemTooltipText::Duration(Examine.CooldownSeconds),
				AcItemTooltipText::Duration(RemainingSeconds));
		}
		else
		{
			Card.CooldownLine = FText::Format(LOCTEXT("CooldownOnly", "Cooldown {0}"),
				AcItemTooltipText::Duration(Examine.CooldownSeconds));
		}
	}
	if (!EnchantmentNames.IsEmpty())
	{
		Card.ActiveEnchantmentCount = EnchantmentCount;
		Card.EnchantmentsSummary = FText::Join(LOCTEXT("EnchSep", ", "), EnchantmentNames);
		if (bTruncated && OwnCount == 0 && Card.SpellsMoreNote.IsEmpty())
		{
			Card.EnchantmentsNote = LOCTEXT("SpellsListIncomplete", "Some spells or enchantments are not listed.");
		}
		Card.EnchantmentsTone = bAnyHarmfulEnchantment ? EAcUiTone::Negative : EAcUiTone::Positive;
	}
}

static FText FormatWieldReq(const AcItemExamineLines::FContext& Context, int32 Kind, int32 Id, int32 Need,
	int32 Index, EAcUiTone& OutTone)
{
	const UAcCharacterModel* Character = Context.Character != nullptr && Context.Character->IsValid()
		? Context.Character : nullptr;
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
		return FText::Format(Kind == 11 ? LOCTEXT("ReqCreature", "{0} type")
			: LOCTEXT("ReqNamed", "{0} {1}"), Name, Number);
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
			OutTone = RequirementTone(true, static_cast<int32>(Skill.AdvancementClass) >= Need);
			return FText::Format(Need >= static_cast<int32>(EAcCharacterAdvancementClass::Specialized)
				? LOCTEXT("ReqSpecialized", "Specialized {0}") : LOCTEXT("ReqTrained", "Trained {0}"), Name);
		}
		const bool bBase = Kind == WieldBaseSkill;
		OutTone = RequirementTone(true, (bBase ? Skill.BaseValue : Skill.EffectiveValue) >= Need);
		return FText::Format(bBase ? LOCTEXT("ReqBaseNamed", "Base {0} {1}")
			: LOCTEXT("ReqNamed", "{0} {1}"), Name, Number);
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
		FAcCharacterStatValue Attr;
		const bool bKnown = Character != nullptr && Character->FindPrimary(Id, Attr);
		OutTone = RequirementTone(bKnown, (bBase ? Attr.BaseValue : Attr.EffectiveValue) >= Need);
		return FText::Format(bBase ? LOCTEXT("ReqBaseNamed", "Base {0} {1}")
			: LOCTEXT("ReqNamed", "{0} {1}"), Name, Number);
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
		OutTone = RequirementTone(bKnown, (bBase ? Vital.BaseValue : Vital.EffectiveValue) >= Need);
		return FText::Format(bBase ? LOCTEXT("ReqBaseNamed", "Base {0} {1}")
			: LOCTEXT("ReqNamed", "{0} {1}"), Name, Number);
	}
	case WieldLevel:
		OutTone = RequirementTone(Character != nullptr, Character != nullptr && Character->GetLevel() >= Need);
		return FText::Format(LOCTEXT("ReqLevel", "Level {0}"), Number);
	case WieldHeritage:
	{
		const FText Race = AcItemTooltipText::HeritageName(Id);
		if (Race.IsEmpty())
		{
			return FText::GetEmpty();
		}
		const UAcUiInventoryModel* Inventory = Context.Domain != nullptr ? Context.Domain->GetModel() : nullptr;
		const bool bKnown = Inventory != nullptr && Inventory->IsHeritageKnown();
		OutTone = RequirementTone(bKnown, bKnown && Inventory->GetHeritageGroup() == Id);
		return FText::Format(LOCTEXT("ReqRace", "{0} race"), Race);
	}
	default:
		return FText::GetEmpty();
	}
}

static void PopulateRequires(const AcItemExamineLines::FContext& Context, FAcUiHoverCardData& Card)
{
	const FAcUiInventoryDetail* Detail = Context.Detail;
	if (Detail == nullptr)
	{
		return;
	}
	const UAcCharacterModel* Character = Context.Character != nullptr && Context.Character->IsValid()
		? Context.Character : nullptr;
	const FAcItemUse& Use = Detail->Extras.Use;
	const FAcItemLines& Lines = Detail->Extras.Lines;
	const FAcItemDetailExtras& Extras = Detail->Extras;

	const FText Restriction = AcItemExamineLines::LevelRestriction(Use);
	if (!Restriction.IsEmpty())
	{
		const bool bKnown = Character != nullptr;
		const bool bMet = bKnown && !AcItemExamineLines::IsOutsideLevelRestriction(Use, Character->GetLevel());
		AddRow(Card.Requires, LOCTEXT("ReqRestrict", "Restricted"), Restriction, RequirementTone(bKnown, bMet));
	}
	if (Lines.Has(AC_ITEM_LINES_ALLOWED_WIELDER))
	{
		const FText Allowed = Lines.Has(AC_ITEM_LINES_ALLOWED_NAME) && !Lines.AllowedName.IsEmpty()
			? FText::FromString(Lines.AllowedName) : LOCTEXT("ReqOrigOwner", "Original owner");
		AddRow(Card.Requires, LOCTEXT("ReqWield", "Wield"), Allowed);
	}
	if (Detail->HasValue(AC_ITEM_DETAIL_VALUE_WIELD_REQUIREMENTS) &&
		Detail->HasValue(AC_ITEM_DETAIL_VALUE_WIELD_DIFFICULTY))
	{
		EAcUiTone Tone = EAcUiTone::Normal;
		const FText Words = FormatWieldReq(Context, Detail->Values[AC_ITEM_DETAIL_VALUE_WIELD_REQUIREMENTS],
			AcHoverCardFacts::DetailValueOr(*Detail, AC_ITEM_DETAIL_VALUE_WIELD_SKILL_TYPE, 0),
			Detail->Values[AC_ITEM_DETAIL_VALUE_WIELD_DIFFICULTY], 0, Tone);
		if (!Words.IsEmpty())
		{
			AddRow(Card.Requires, LOCTEXT("ReqWield", "Wield"), Words, Tone);
		}
	}
	for (int32 Index = 0; Index < 3; ++Index)
	{
		if (!Extras.Has(AC_ITEM_DETAIL_EXTRA_REQUIREMENT_2 << Index))
		{
			continue;
		}
		const FAcItemDetailExtras::FRequirement& Req = Extras.Requirements[Index];
		EAcUiTone Tone = EAcUiTone::Normal;
		const FText Words = FormatWieldReq(Context, Req.Kind, Req.SkillType, Req.Difficulty, Index + 1, Tone);
		if (!Words.IsEmpty())
		{
			AddRow(Card.Requires, LOCTEXT("ReqWield", "Wield"), Words, Tone);
		}
	}
	if (Use.Has(AC_ITEM_USE_LEVEL))
	{
		const bool bKnown = Character != nullptr;
		AddRow(Card.Requires, LOCTEXT("ReqUse", "Use"),
			FText::Format(LOCTEXT("ReqLevel", "Level {0}"), FText::AsNumber(Use.UseLevel)),
			RequirementTone(bKnown, bKnown && Character->GetLevel() >= Use.UseLevel));
	}
	if (Use.Has(AC_ITEM_USE_SKILL))
	{
		FAcCharacterSkillValue Skill;
		const bool bKnown = Character != nullptr && Character->FindSkill(Use.UseSkill, Skill);
		const FString& Name = Use.UseSkillName.IsEmpty() ? Skill.Name : Use.UseSkillName;
		const FText SkillName = Name.IsEmpty() ? LOCTEXT("ReqUnknownSkill", "Unknown Skill") : FText::FromString(Name);
		AddRow(Card.Requires, LOCTEXT("ReqUse", "Use"),
			FText::Format(LOCTEXT("ReqNamed", "{0} {1}"), SkillName, FText::AsNumber(Use.UseSkillLevel)),
			RequirementTone(bKnown, bKnown && Skill.EffectiveValue >= Use.UseSkillLevel));
	}
	if (Use.Has(AC_ITEM_USE_SPECIALIZED))
	{
		FAcCharacterSkillValue Skill;
		const bool bKnown = Character != nullptr && Character->FindSkill(Use.SpecializedSkill, Skill);
		const FString& Name = Use.SpecializedSkillName.IsEmpty() ? Skill.Name : Use.SpecializedSkillName;
		const FText SkillName = Name.IsEmpty() ? LOCTEXT("ReqUnknownSkill", "Unknown Skill") : FText::FromString(Name);
		AddRow(Card.Requires, LOCTEXT("ReqUse", "Use"),
			FText::Format(LOCTEXT("ReqSpecialized", "Specialized {0}"), SkillName),
			RequirementTone(bKnown, bKnown && Skill.AdvancementClass == EAcCharacterAdvancementClass::Specialized));
	}
	if (Detail->HasValue(AC_ITEM_DETAIL_VALUE_ARCANE_LORE) && Detail->Values[AC_ITEM_DETAIL_VALUE_ARCANE_LORE] > 0)
	{
		const int32 Need = Detail->Values[AC_ITEM_DETAIL_VALUE_ARCANE_LORE];
		FAcCharacterSkillValue Lore;
		const bool bKnown = Character != nullptr && Character->FindSkill(ArcaneLoreSkillId, Lore);
		AddRow(Card.Requires, LOCTEXT("ReqActivate", "Activation"),
			FText::Format(LOCTEXT("ReqArcaneLore", "Arcane Lore {0}"), FText::AsNumber(Need)),
			RequirementTone(bKnown, bKnown && Lore.EffectiveValue >= Need));
	}
	if (Lines.Has(AC_ITEM_LINES_ALLEGIANCE_RANK))
	{
		AddRow(Card.Requires, LOCTEXT("ReqActivate", "Activation"),
			FText::Format(LOCTEXT("ReqAllegiance", "Allegiance Rank {0}"), FText::AsNumber(Lines.AllegianceRank)));
	}
	if (Lines.Has(AC_ITEM_LINES_HERITAGE) && !Lines.HeritageName.IsEmpty())
	{
		AddRow(Card.Requires, LOCTEXT("ReqActivate", "Activation"), FText::FromString(Lines.HeritageName));
	}
	if (Detail->HasValue(AC_ITEM_DETAIL_VALUE_SKILL_LEVEL_LIMIT) &&
		Detail->Values[AC_ITEM_DETAIL_VALUE_SKILL_LEVEL_LIMIT] > 0)
	{
		const int32 Need = Detail->Values[AC_ITEM_DETAIL_VALUE_SKILL_LEVEL_LIMIT];
		FAcCharacterSkillValue Skill;
		const bool bKnown = Character != nullptr && Detail->HasValue(AC_ITEM_DETAIL_VALUE_ACTIVATION_SKILL) &&
			Character->FindSkill(Detail->Values[AC_ITEM_DETAIL_VALUE_ACTIVATION_SKILL], Skill) && !Skill.Name.IsEmpty();
		AddRow(Card.Requires, LOCTEXT("ReqActivate", "Activation"),
			FText::Format(LOCTEXT("ReqNamed", "{0} {1}"),
				bKnown ? FText::FromString(Skill.Name) : LOCTEXT("ReqSkillFallback", "Skill"), FText::AsNumber(Need)),
			RequirementTone(bKnown, bKnown && Skill.EffectiveValue >= Need));
	}
	if (Lines.Has(AC_ITEM_LINES_ATTRIBUTE))
	{
		AddRow(Card.Requires, LOCTEXT("ReqActivate", "Activation"),
			FText::Format(LOCTEXT("ReqNamed", "{0} {1}"), FText::FromString(Lines.AttributeName),
				FText::AsNumber(Lines.AttributeLevel)));
	}
	if (Lines.Has(AC_ITEM_LINES_VITAL))
	{
		AddRow(Card.Requires, LOCTEXT("ReqActivate", "Activation"),
			FText::Format(LOCTEXT("ReqNamed", "{0} {1}"), FText::FromString(Lines.VitalName),
				FText::AsNumber(Lines.VitalLevel)));
	}
	if (Lines.Has(AC_ITEM_LINES_ALLOWED_ACTIVATOR))
	{
		AddStandaloneRow(Card.Requires, Lines.Has(AC_ITEM_LINES_ALLOWED_NAME) && !Lines.AllowedName.IsEmpty()
			? FText::Format(LOCTEXT("ReqOnlyActivator", "Only {0} can activate it."), FText::FromString(Lines.AllowedName))
			: LOCTEXT("ReqOnlyOrigActivator", "Only its original owner can activate it."));
	}
}

static bool MatchesTitle(const FString& Candidate, const FString& Title)
{
	return Candidate.TrimStartAndEnd().Equals(Title.TrimStartAndEnd(), ESearchCase::IgnoreCase);
}

static void AddBodyNoteIfUseful(TArray<FAcUiHoverCardNote>& Out, const FString& Text, const FString& Title,
	EAcUiTone Tone = EAcUiTone::Normal)
{
	const FString Trimmed = Text.TrimStartAndEnd();
	if (Trimmed.IsEmpty() || MatchesTitle(Trimmed, Title))
	{
		return;
	}
	Out.Add({FText::FromString(Trimmed), Tone});
}

FAcUiRichTooltipContent AcHoverCardBuilder::BuildItemCard(const AcItemExamineLines::FContext& Context,
	const FAcUiItemArt& HeadIcon, const FAcUiRichTooltipContent& TradeLines, const FItemStatus& Status,
	TFunctionRef<UTexture2D*(int64 Did, bool bRequired)> ResolveIcon)
{
	TSharedRef<FAcUiHoverCardData> Card = MakeShared<FAcUiHoverCardData>();
	const FAcUiInventoryItem& Item = Context.Item;
	const FAcUiInventoryDetail* Detail = Context.Detail;

	// 1. Head.
	Card->HeadIcon = HeadIcon;
	const FString TitleString = Item.Name.IsEmpty() ? LOCTEXT("FallbackItemName", "Item").ToString() : Item.Name;
	Card->Title = FText::FromString(TitleString);
	const UMattekarPlayerSettings* Settings = UMattekarPlayerSettings::Get();
	if (Settings != nullptr && Settings->GetColorItemsByCantrip() && Detail != nullptr)
	{
		Card->TitleColorToken = AcCantripTier::TitleColorToken(
			AcCantripTier::Resolve(Item.UiEffects, AcCantripTier::IsContainer(Item), Detail, Context.Magic));
	}
	Card->Subtitle = AcHoverCardFacts::ItemSubtitle(Context);

	// Optional vendor trade lines.
	for (const FAcUiRichTooltipLine& Line : TradeLines.Lines)
	{
		if (Line.Kind == EAcUiRichTooltipLineKind::Row)
		{
			AddRow(Card->TradeRows, Line.Text, Line.Value, Line.Tone, false, Line.Icon);
		}
		else if (Line.Kind == EAcUiRichTooltipLineKind::Note)
		{
			AddStandaloneRow(Card->TradeRows, Line.Text, Line.Tone);
		}
	}

	// 2-9. Sections in spec order.
	PopulateMainFigures(Context, *Card);
	if (Detail != nullptr)
	{
		PopulateProtections(Context, ResolveIcon, *Card);
		PopulateRatings(*Detail, *Card);
	}
	PopulatePropertiesAndTags(Context, *Card);
	PopulateSpellsAndEnchantments(Context, *Card);
	PopulateRequires(Context, *Card);

	// 10. Text: at most 3 lines when card has Spells or Protections, else 6.
	Card->MaxBodyLines = (!Card->Spells.IsEmpty() || !Card->Protections.IsEmpty()) ? 3 : 6;
	if (Detail != nullptr)
	{
		if (Detail->Extras.Use.Has(AC_ITEM_USE_TEXT))
		{
			AddBodyNoteIfUseful(Card->BodyNotes, Detail->Extras.Use.UseText, TitleString, EAcUiTone::Normal);
		}
		if (!Detail->Text.IsEmpty())
		{
			FString Inscription = Detail->Text.TrimStartAndEnd();
			if (!Detail->Extras.Inscription.ScribeName.IsEmpty())
			{
				Inscription += FString::Printf(TEXT(" --%s"), *Detail->Extras.Inscription.ScribeName);
			}
			AddBodyNoteIfUseful(Card->BodyNotes, Inscription, TitleString, EAcUiTone::Normal);
		}
		if (Detail->Extras.Examine.Has(AC_ITEM_EXAMINE_DESCRIPTION))
		{
			AddBodyNoteIfUseful(Card->BodyNotes, Detail->Extras.Examine.Description, TitleString, EAcUiTone::Normal);
		}
	}
	if (!Status.PlaceWarning.IsEmpty())
	{
		AddBodyNoteIfUseful(Card->BodyNotes, Status.PlaceWarning.ToString(), TitleString, EAcUiTone::Warning);
	}
	if (Status.bRequestPending)
	{
		Card->BodyNotes.Add({LOCTEXT("StatusAppraising", "Appraising..."), EAcUiTone::Muted});
	}
	else if (Status.bHoverAppraised)
	{
		if (Detail != nullptr && Detail->AppraisalState == EAcUiInventoryDetailState::Failed)
		{
			Card->BodyNotes.Add({LOCTEXT("StatusAppraiseFailed", "The appraisal failed."), EAcUiTone::Warning});
		}
		else if (Detail == nullptr || Detail->AppraisalState != EAcUiInventoryDetailState::Known)
		{
			Card->BodyNotes.Add({Status.bRequestAbandoned
				? AcShellGamepad::ForDevice(LOCTEXT("StatusUnanswered", "The appraisal did not come back. Point at it again to retry."),
					LOCTEXT("StatusUnansweredPad", "The appraisal did not come back. Move to it again to retry."))
				: Status.bRequestWaiting ? LOCTEXT("StatusAppraising", "Appraising...")
				: AcShellGamepad::ForDevice(LOCTEXT("StatusNeedsAppraise", "Point at it to appraise."),
					LOCTEXT("StatusNeedsAppraisePad", "Not appraised yet.")), EAcUiTone::Muted});
		}
	}
	else if (Detail != nullptr && Detail->AppraisalState == EAcUiInventoryDetailState::Failed)
	{
		Card->BodyNotes.Add({LOCTEXT("StatusInspectFailed", "The appraisal failed. Inspect to try again."), EAcUiTone::Warning});
	}
	if (!Status.ActionHint.IsEmpty())
	{
		Card->BodyNotes.Add({Status.ActionHint, EAcUiTone::Muted});
	}

	// 11. Foot: Value (left) and Burden (right).
	Card->bShowFoot = true;
	Card->HeldItemId = Item.Iid;
	Card->AvailableRoom = Status.AvailableRoom;
	if (const TOptional<int32> Value = AcItemExamineLines::CurrentValue(Context))
	{
		Card->ValueText = FText::AsNumber(Value.GetValue());
	}
	if (const TOptional<int32> Burden = AcItemExamineLines::CurrentBurden(Context))
	{
		Card->BurdenText = FText::AsNumber(Burden.GetValue());
	}

	FAcUiRichTooltipContent Content;
	Content.HoverCard = Card;
	return Content;
}

FText AcHoverCardBuilder::FullSchoolName(int32 School)
{
	switch (School)
	{
	case 1: return LOCTEXT("SchoolWar", "War Magic");
	case 2: return LOCTEXT("SchoolLife", "Life Magic");
	case 3: return LOCTEXT("SchoolItem", "Item Enchantment");
	case 4: return LOCTEXT("SchoolCreature", "Creature Enchantment");
	case 5: return LOCTEXT("SchoolVoid", "Void Magic");
	default: return FText::GetEmpty();
	}
}

FText AcHoverCardBuilder::FormatBaseDuration(float DurationSeconds)
{
	if (!FMath::IsFinite(DurationSeconds) || DurationSeconds <= 0.0f)
	{
		return FText::GetEmpty();
	}
	const int32 TotalSeconds = FMath::RoundToInt32(DurationSeconds);
	if (TotalSeconds < 60)
	{
		return FText::Format(LOCTEXT("DurSeconds", "{0} {0}|plural(one=second,other=seconds)"),
			FText::AsNumber(TotalSeconds));
	}
	if (TotalSeconds % 60 == 0)
	{
		const int32 Minutes = TotalSeconds / 60;
		return FText::Format(LOCTEXT("DurMinutes", "{0} {0}|plural(one=minute,other=minutes)"),
			FText::AsNumber(Minutes));
	}
	return AcItemTooltipText::Duration(static_cast<double>(TotalSeconds));
}

FAcUiRichTooltipContent AcHoverCardBuilder::BuildSpellCard(const FAcMagicSpellValue& Spell,
	const FAcUiItemArt& HeadIcon, const FText& ExtraNote, const FVector2D& AvailableRoom)
{
	TSharedRef<FAcUiHoverCardData> Card = MakeShared<FAcUiHoverCardData>();
	Card->HeadIcon = HeadIcon;
	Card->Title = FText::FromString(Spell.Name.IsEmpty() ? LOCTEXT("FallbackSpell", "Spell").ToString() : Spell.Name);
	Card->Subtitle = FullSchoolName(Spell.School);
	Card->AvailableRoom = AvailableRoom;

	if (Spell.Power > 0)
	{
		AddRow(Card->MainFigures, LOCTEXT("SpellDifficulty", "Difficulty"), FText::AsNumber(Spell.Power));
	}
	if (Spell.BaseMana > 0)
	{
		AddRow(Card->MainFigures, LOCTEXT("SpellBaseMana", "Base Mana"), FText::AsNumber(Spell.BaseMana));
	}
	const bool bSelfTargeted = (static_cast<uint32>(Spell.Bitfield) & AcSpellIconArt::SelfTargetedBit) != 0u;
	if (bSelfTargeted)
	{
		AddRow(Card->MainFigures, LOCTEXT("SpellTarget", "Target"), LOCTEXT("SpellTargetSelf", "Self"));
	}
	else if (Spell.BaseRange > 0.0f || Spell.RangePerSkill > 0.0f)
	{
		const FString RangeText = Spell.RangePerSkill > 0.0001f
			? FString::Printf(TEXT("%.1f m + %.3f m per skill point"), Spell.BaseRange, Spell.RangePerSkill)
			: FString::Printf(TEXT("%.1f m"), Spell.BaseRange);
		AddRow(Card->MainFigures, LOCTEXT("SpellRange", "Range"), FText::FromString(RangeText));
	}
	const FText Duration = FormatBaseDuration(Spell.DurationSeconds);
	if (!Duration.IsEmpty())
	{
		AddRow(Card->MainFigures, LOCTEXT("SpellBaseDuration", "Base Duration"), Duration);
	}

	Card->MaxBodyLines = 6;
	if (!Spell.Description.IsEmpty())
	{
		Card->BodyNotes.Add({FText::FromString(Spell.Description.TrimStartAndEnd()), EAcUiTone::Normal});
	}
	if (!ExtraNote.IsEmpty())
	{
		Card->BodyNotes.Add({ExtraNote, EAcUiTone::Muted});
	}
	Card->bShowFoot = false;

	FAcUiRichTooltipContent Content;
	Content.HoverCard = Card;
	return Content;
}

FAcUiRichTooltipContent AcHoverCardBuilder::BuildEffectCard(const FAcMagicEffectValue& Effect,
	const FAcMagicSpellValue* SpellDefinition, const FAcUiItemArt& HeadIcon, const FText& RemainingNote,
	const FVector2D& AvailableRoom)
{
	if (SpellDefinition != nullptr)
	{
		FAcMagicSpellValue Combined = *SpellDefinition;
		if (!Effect.Name.IsEmpty())
		{
			Combined.Name = Effect.Name;
		}
		if (!Effect.Description.IsEmpty())
		{
			Combined.Description = Effect.Description;
		}
		if (Combined.DurationSeconds <= 0.0f && Effect.DurationSeconds > 0.0f)
		{
			Combined.DurationSeconds = Effect.DurationSeconds;
		}
		return BuildSpellCard(Combined, HeadIcon, RemainingNote, AvailableRoom);
	}
	FAcMagicSpellValue Minimal;
	Minimal.SpellId = Effect.SpellId;
	Minimal.Name = Effect.Name;
	Minimal.Description = Effect.Description;
	Minimal.DurationSeconds = Effect.DurationSeconds;
	Minimal.Bitfield = Effect.Bitfield;
	Minimal.ScarabLevel = Effect.ScarabLevel;
	return BuildSpellCard(Minimal, HeadIcon, RemainingNote, AvailableRoom);
}

#undef LOCTEXT_NAMESPACE
