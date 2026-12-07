#include "AcItemTooltipText.h"
#include "AcInventoryHelpers.h"

#include "AcBridgeReaderTypes.h"
#include "AcCore/AcItemNames.h"
#include "AcMagicWidgetParts.h"

#include "Containers/StringConv.h"
#include "Math/UnrealMathUtility.h"

#define LOCTEXT_NAMESPACE "MattekarInventory"

namespace AcItemTooltipText
{
	// Retail clamps a protection at twice the base (AppraisalSystem::DamageResistanceToString).
	static constexpr double ProtectionClamp = 2.0;

	static FText Signed(const FText& Magnitude, bool bNegative)
	{
		return bNegative ? FText::Format(LOCTEXT("SignedMinus", "-{0}"), Magnitude)
			: FText::Format(LOCTEXT("SignedPlus", "+{0}"), Magnitude);
	}

	// Retail reads a modifier this close to zero as none, whichever its sign.
	static bool IsNoProtection(float Modifier)
	{
		return FMath::Abs(Modifier) <= 0.0002f;
	}

	FText ProtectionWord(float Modifier, bool bRetailExamination)
	{
		if (IsNoProtection(Modifier))
		{
			return bRetailExamination ? LOCTEXT("RetailProtectionNone", "No") : LOCTEXT("ProtectionNone", "None");
		}
		if (Modifier < 0.0f)
		{
			return LOCTEXT("ProtectionHarmful", "Harmful");
		}
		// Stock compares the float modifier before rounding the displayed armor.
		const float Size = FMath::Min(Modifier, static_cast<float>(ProtectionClamp));
		if (Size < 0.4f)
		{
			return LOCTEXT("ProtectionPoor", "Poor");
		}
		if (Size < 0.8f)
		{
			return bRetailExamination ? LOCTEXT("RetailProtectionBelowAverage", "Below Average")
				: LOCTEXT("ProtectionBelowAverage", "Below average");
		}
		if (Size < 1.2f)
		{
			return LOCTEXT("ProtectionAverage", "Average");
		}
		if (Size < 1.6f)
		{
			return bRetailExamination ? LOCTEXT("RetailProtectionAboveAverage", "Above Average")
				: LOCTEXT("ProtectionAboveAverage", "Above average");
		}
		if (Size < static_cast<float>(ProtectionClamp))
		{
			return LOCTEXT("ProtectionExcellent", "Excellent");
		}
		return LOCTEXT("ProtectionUnparalleled", "Unparalleled");
	}

	FText Protection(int32 ArmorLevel, float Modifier, bool bRetailExamination)
	{
		const FText Word = ProtectionWord(Modifier, bRetailExamination);
		if (ArmorLevel <= 0)
		{
			return Word;
		}
		const double Clamped = FMath::Min(static_cast<double>(Modifier), ProtectionClamp);
		if (bRetailExamination)
		{
			return FText::Format(LOCTEXT("RetailProtectionWithArmor", "{0}  ({1})"), Word,
				FText::AsCultureInvariant(FString::Printf(TEXT("%.0f"), IsNoProtection(Modifier) ? 0.0 : ArmorLevel * Clamped)));
		}
		if (IsNoProtection(Modifier))
		{
			return Word;
		}
		return FText::Format(LOCTEXT("ProtectionWithArmor", "{0} ({1})"), Word,
			FText::AsNumber(FMath::RoundToInt64(ArmorLevel * Clamped)));
	}

	FText SpeedWord(int32 WeaponTime, bool bRetailExamination)
	{
		if (WeaponTime < 11)
		{
			return bRetailExamination ? LOCTEXT("RetailSpeedVeryFast", "Very Fast") : LOCTEXT("SpeedVeryFast", "Very fast");
		}
		if (WeaponTime < 31)
		{
			return LOCTEXT("SpeedFast", "Fast");
		}
		if (WeaponTime <= 49)
		{
			return LOCTEXT("SpeedAverage", "Average");
		}
		if (WeaponTime < 80)
		{
			return LOCTEXT("SpeedSlow", "Slow");
		}
		return bRetailExamination ? LOCTEXT("RetailSpeedVerySlow", "Very Slow") : LOCTEXT("SpeedVerySlow", "Very slow");
	}

	FText Speed(int32 WeaponTime, bool bRetailExamination)
	{
		return FText::Format(LOCTEXT("SpeedWithTime", "{0} ({1})"), SpeedWord(WeaponTime, bRetailExamination),
			FText::AsNumber(WeaponTime));
	}

	FText WorkmanshipWord(int32 Workmanship)
	{
		static const FText Words[] = {
			LOCTEXT("WorkPoorly", "Poorly crafted"),
			LOCTEXT("WorkWell", "Well-crafted"),
			LOCTEXT("WorkFinely", "Finely crafted"),
			LOCTEXT("WorkExquisitely", "Exquisitely crafted"),
			LOCTEXT("WorkMagnificent", "Magnificent"),
			LOCTEXT("WorkNearlyFlawless", "Nearly flawless"),
			LOCTEXT("WorkFlawless", "Flawless"),
			LOCTEXT("WorkUtterlyFlawless", "Utterly flawless"),
			LOCTEXT("WorkIncomparable", "Incomparable"),
			LOCTEXT("WorkPriceless", "Priceless"),
		};
		return Words[FMath::Clamp(Workmanship, 1, 10) - 1];
	}

	FText Workmanship(double Workmanship)
	{
		if (Workmanship < 1.0)
		{
			return FText::GetEmpty();
		}
		// Retail words an average by its nearest whole (ShowTinkeringInfo's _ftol(w + 0.5)).
		const int32 Whole = FMath::FloorToInt32(Workmanship + 0.5);
		const bool bFraction = !FMath::IsNearlyEqual(Workmanship, static_cast<double>(Whole), 0.005);
		FNumberFormattingOptions Options;
		Options.MinimumFractionalDigits = bFraction ? 2 : 0;
		Options.MaximumFractionalDigits = bFraction ? 2 : 0;
		return FText::Format(LOCTEXT("WorkmanshipWithNumber", "{0} ({1})"), WorkmanshipWord(Whole),
			FText::AsNumber(Workmanship, &Options));
	}

	int32 MissileRangeYards(double MaxVelocity)
	{
		const double Yards = FMath::Min(MaxVelocity * MaxVelocity * 0.102040816326531 * 1.094, 85.0);
		if (Yards < 10.0)
		{
			return static_cast<int32>(FMath::CeilToDouble(Yards));
		}
		const int32 Whole = static_cast<int32>(Yards);
		return Whole - Whole % 5;
	}

	FText Bonus(double Multiplier)
	{
		const int64 Percent = FMath::RoundToInt64((Multiplier - 1.0) * 100.0);
		return Signed(FText::Format(LOCTEXT("PercentWhole", "{0}%"), FText::AsNumber(FMath::Abs(Percent))), Percent < 0);
	}

	FText SmallBonus(double Multiplier)
	{
		const double Percent = FMath::RoundToDouble((Multiplier - 1.0) * 1000.0) / 10.0;
		FNumberFormattingOptions Options;
		Options.MinimumFractionalDigits = 1;
		Options.MaximumFractionalDigits = 1;
		return Signed(FText::Format(LOCTEXT("PercentTenth", "{0}%"), FText::AsNumber(FMath::Abs(Percent), &Options)),
			Percent < 0.0);
	}

	bool IsNoBonus(double Multiplier)
	{
		return FMath::Abs(Multiplier - 1.0) < 0.0005;
	}

	FText DamageRange(int32 MaxDamage, double Variance, bool bRetailExamination)
	{
		const double Least = FMath::Max(0.0, MaxDamage * (1.0 - FMath::Clamp(Variance, 0.0, 1.0)));
		if (bRetailExamination)
		{
			return FText::AsCultureInvariant(Least == MaxDamage ? FString::Printf(TEXT("%d"), MaxDamage)
				: FString::Printf(TEXT("%.3g - %d"), Least, MaxDamage));
		}
		if (FMath::IsNearlyEqual(Least, static_cast<double>(MaxDamage), 0.005))
		{
			return FText::AsNumber(MaxDamage);
		}
		// Three significant figures, as the panel's %.3g writes the least.
		FNumberFormattingOptions Options;
		Options.MinimumFractionalDigits = 0;
		Options.MaximumFractionalDigits = Least < 10.0 ? 2 : Least < 100.0 ? 1 : 0;
		Options.UseGrouping = true;
		return FText::Format(LOCTEXT("DamageRange", "{0}-{1}"), FText::AsNumber(Least, &Options),
			FText::AsNumber(MaxDamage));
	}

	FText MaterialName(int32 MaterialType)
	{
		const std::string_view Name = AcCore::GetMaterialName(static_cast<uint32>(MaterialType));
		return Name.empty() ? FText::GetEmpty() : FText::AsCultureInvariant(UTF8_TO_TCHAR(Name.data()));
	}

	FText AttributeName(int32 AttributeId)
	{
		static const FText Names[] = {
			LOCTEXT("AttributeStrength", "Strength"), LOCTEXT("AttributeEndurance", "Endurance"),
			LOCTEXT("AttributeQuickness", "Quickness"), LOCTEXT("AttributeCoordination", "Coordination"),
			LOCTEXT("AttributeFocus", "Focus"), LOCTEXT("AttributeSelf", "Self"),
		};
		return AttributeId >= 1 && AttributeId <= UE_ARRAY_COUNT(Names) ? Names[AttributeId - 1] : FText::GetEmpty();
	}

	FText VitalName(int32 VitalId)
	{
		switch (VitalId)
		{
		case 1: return LOCTEXT("VitalHealth", "Health");
		case 3: return LOCTEXT("VitalStamina", "Stamina");
		case 5: return LOCTEXT("VitalMana", "Mana");
		default: return FText::GetEmpty();
		}
	}

	FText TimeLeft(double Seconds)
	{
		return FText::Format(LOCTEXT("TimeLeft", "{0} left"),
			AcMagicWidgetParts::DurationText(static_cast<float>(FMath::Max(0.0, Seconds))));
	}

	FText Duration(double Seconds)
	{
		// Retail truncates to whole seconds (_ftol) and counts a month as 30 days.
		int64 Total = FMath::IsFinite(Seconds) ? static_cast<int64>(FMath::Clamp(Seconds, 0.0, 4294967295.0)) : 0;
		static constexpr int64 Units[] = {2592000, 86400, 3600, 60};
		static const TCHAR* Suffixes[] = {TEXT("mo"), TEXT("d"), TEXT("h"), TEXT("m")};
		FString Out;
		for (int32 Index = 0; Index < UE_ARRAY_COUNT(Units); ++Index)
		{
			const int64 Count = Total / Units[Index];
			Total %= Units[Index];
			if (Count != 0)
			{
				Out += FString::Printf(TEXT("%lld%s "), Count, Suffixes[Index]);
			}
		}
		Out += FString::Printf(TEXT("%llds"), Total);
		return FText::AsCultureInvariant(Out);
	}

	FText HeritageName(int32 HeritageGroup)
	{
		static const FText Names[] = {
			LOCTEXT("HeritageAluvian", "Aluvian"), LOCTEXT("HeritageGharundim", "Gharu'ndim"),
			LOCTEXT("HeritageSho", "Sho"), LOCTEXT("HeritageViamontian", "Viamontian"),
			LOCTEXT("HeritageUmbraen", "Umbraen"), LOCTEXT("HeritageGearKnight", "Gear Knight"),
			LOCTEXT("HeritageTumerok", "Tumerok"), LOCTEXT("HeritageLugian", "Lugian"),
			LOCTEXT("HeritageEmpyrean", "Empyrean"), LOCTEXT("HeritagePenumbraen", "Penumbraen"),
			LOCTEXT("HeritageUndead", "Undead"), LOCTEXT("HeritageOlthoi", "Olthoi"),
			LOCTEXT("HeritageOlthoiAcid", "Olthoi"),
		};
		return HeritageGroup >= 1 && HeritageGroup <= UE_ARRAY_COUNT(Names) ? Names[HeritageGroup - 1] : FText::GetEmpty();
	}

	FText SetName(int32 SetId)
	{
		// ItemExamineUI::ShowSet's switch (jump table 0x4AF204): the literal each id prints. Retail
		// repeats a few names for ids it had not given their own (57, 67, 74, 75, 79).
		switch (SetId)
		{
		case 4: return LOCTEXT("Set4", "Carraida's Benediction");
		case 5: return LOCTEXT("Set5", "Noble Relic");
		case 6: return LOCTEXT("Set6", "Ancient Relic");
		case 7: return LOCTEXT("Set7", "Alduressa Relic");
		case 8: return LOCTEXT("Set8", "Shou-jen");
		case 9: return LOCTEXT("Set9", "Empyrean Rings");
		case 10: return LOCTEXT("Set10", "Arm, Mind, Heart");
		case 11: return LOCTEXT("Set11", "Coat of Perfect Light");
		case 12: return LOCTEXT("Set12", "Leggings of Perfect Light");
		case 13: return LOCTEXT("Set13", "Soldier's");
		case 14: return LOCTEXT("Set14", "Adept's");
		case 15: return LOCTEXT("Set15", "Archer's");
		case 16: return LOCTEXT("Set16", "Defender's");
		case 17: return LOCTEXT("Set17", "Tinker's");
		case 18: return LOCTEXT("Set18", "Crafter's");
		case 19: return LOCTEXT("Set19", "Hearty");
		case 20: return LOCTEXT("Set20", "Dexterous");
		case 21: return LOCTEXT("Set21", "Wise");
		case 22: return LOCTEXT("Set22", "Swift");
		case 23: return LOCTEXT("Set23", "Hardened");
		case 24: return LOCTEXT("Set24", "Reinforced");
		case 25: return LOCTEXT("Set25", "Interlocking");
		case 26: return LOCTEXT("Set26", "Flame Proof");
		case 27: return LOCTEXT("Set27", "Acid Proof");
		case 28: return LOCTEXT("Set28", "Cold Proof");
		case 29: return LOCTEXT("Set29", "Lightning Proof");
		case 30: return LOCTEXT("Set30", "Dedication");
		case 31: return LOCTEXT("Set31", "Gladiatorial Clothing");
		case 32: return LOCTEXT("Set32", "Ceremonial Clothing");
		case 33: return LOCTEXT("Set33", "Protective Clothing");
		case 35: return LOCTEXT("Set35", "Sigil of Defense");
		case 36: return LOCTEXT("Set36", "Sigil of Destruction");
		case 37: return LOCTEXT("Set37", "Sigil of Fury");
		case 38: return LOCTEXT("Set38", "Sigil of Growth");
		case 39: return LOCTEXT("Set39", "Sigil of Vigor");
		case 40: return LOCTEXT("Set40", "Heroic Protector");
		case 41: return LOCTEXT("Set41", "Heroic Destroyer");
		case 49: return LOCTEXT("Set49", "Weave of Alchemy");
		case 50: return LOCTEXT("Set50", "Weave of Arcane Lore");
		case 51: return LOCTEXT("Set51", "Weave of Armor Tinkering");
		case 52: return LOCTEXT("Set52", "Weave of Assess Person");
		case 53: return LOCTEXT("Set53", "Weave of Light Weapons");
		case 54: return LOCTEXT("Set54", "Weave of Missile Weapons");
		case 55: return LOCTEXT("Set55", "Weave of Cooking");
		case 56: return LOCTEXT("Set56", "Weave of Creature Enchantment");
		case 57: return LOCTEXT("Set57", "Weave of Missile Weapons");
		case 58: return LOCTEXT("Set58", "Weave of Finesse Weapons");
		case 59: return LOCTEXT("Set59", "Weave of Deception");
		case 60: return LOCTEXT("Set60", "Weave of Fletching");
		case 61: return LOCTEXT("Set61", "Weave of Healing");
		case 62: return LOCTEXT("Set62", "Weave of Item Enchantment");
		case 63: return LOCTEXT("Set63", "Weave of Item Tinkering");
		case 64: return LOCTEXT("Set64", "Weave of Leadership");
		case 65: return LOCTEXT("Set65", "Weave of Life Magic");
		case 66: return LOCTEXT("Set66", "Weave of Loyalty");
		case 67: return LOCTEXT("Set67", "Weave of Light Weapons");
		case 68: return LOCTEXT("Set68", "Weave of Magic Defense");
		case 69: return LOCTEXT("Set69", "Weave of Magic Item Tinkering");
		case 70: return LOCTEXT("Set70", "Weave of Mana Conversion");
		case 71: return LOCTEXT("Set71", "Weave of Melee Defense");
		case 72: return LOCTEXT("Set72", "Weave of Missile Defense");
		case 73: return LOCTEXT("Set73", "Weave of Salvaging");
		case 74: return LOCTEXT("Set74", "Weave of Light Weapons");
		case 75: return LOCTEXT("Set75", "Weave of Light Weapons");
		case 76: return LOCTEXT("Set76", "Weave of Heavy Weapons");
		case 77: return LOCTEXT("Set77", "Weave of Missile Weapons");
		case 78: return LOCTEXT("Set78", "Weave of Two Handed Combat");
		case 79: return LOCTEXT("Set79", "Weave of Light Weapons");
		case 80: return LOCTEXT("Set80", "Weave of Void Magic");
		case 81: return LOCTEXT("Set81", "Weave of War Magic");
		case 82: return LOCTEXT("Set82", "Weave of Weapon Tinkering");
		case 83: return LOCTEXT("Set83", "Weave of Assess Creature");
		case 84: return LOCTEXT("Set84", "Weave of Dirty Fighting");
		case 85: return LOCTEXT("Set85", "Weave of Dual Wield");
		case 86: return LOCTEXT("Set86", "Weave of Recklessness");
		case 87: return LOCTEXT("Set87", "Weave of Shield");
		case 88: return LOCTEXT("Set88", "Weave of Sneak Attack");
		case 89: return LOCTEXT("Set89", "Shou-jen Shozoku");
		case 90: return LOCTEXT("Set90", "Weave of Summoning");
		case 91: return LOCTEXT("Set91", "Shrouded Soul");
		case 92: return LOCTEXT("Set92", "Darkened Mind");
		case 93: return LOCTEXT("Set93", "Clouded Spirit");
		case 94: return LOCTEXT("Set94", "Minor Stinging Shrouded Soul");
		case 95: return LOCTEXT("Set95", "Minor Sparking Shrouded Soul");
		case 96: return LOCTEXT("Set96", "Minor Smoldering Shrouded Soul");
		case 97: return LOCTEXT("Set97", "Minor Shivering Shrouded Soul");
		case 98: return LOCTEXT("Set98", "Minor Stinging Darkened Mind");
		case 99: return LOCTEXT("Set99", "Minor Sparking Darkened Mind");
		case 100: return LOCTEXT("Set100", "Minor Smoldering Darkened Mind");
		case 101: return LOCTEXT("Set101", "Minor Shivering Darkened Mind");
		case 102: return LOCTEXT("Set102", "Minor Stinging Clouded Spirit");
		case 103: return LOCTEXT("Set103", "Minor Sparking Clouded Spirit");
		case 104: return LOCTEXT("Set104", "Minor Smoldering Clouded Spirit");
		case 105: return LOCTEXT("Set105", "Minor Shivering Clouded Spirit");
		case 106: return LOCTEXT("Set106", "Major Stinging Shrouded Soul");
		case 107: return LOCTEXT("Set107", "Major Sparking Shrouded Soul");
		case 108: return LOCTEXT("Set108", "Major Smoldering Shrouded Soul");
		case 109: return LOCTEXT("Set109", "Major Shivering Shrouded Soul");
		case 110: return LOCTEXT("Set110", "Major Stinging Darkened Mind");
		case 111: return LOCTEXT("Set111", "Major Sparking Darkened Mind");
		case 112: return LOCTEXT("Set112", "Major Smoldering Darkened Mind");
		case 113: return LOCTEXT("Set113", "Major Shivering Darkened Mind");
		case 114: return LOCTEXT("Set114", "Major Stinging Clouded Spirit");
		case 115: return LOCTEXT("Set115", "Major Sparking Clouded Spirit");
		case 116: return LOCTEXT("Set116", "Major Smoldering Clouded Spirit");
		case 117: return LOCTEXT("Set117", "Major Shivering Clouded Spirit");
		case 118: return LOCTEXT("Set118", "Blackfire Stinging Shrouded Soul");
		case 119: return LOCTEXT("Set119", "Blackfire Sparking Shrouded Soul");
		case 120: return LOCTEXT("Set120", "Blackfire Smoldering Shrouded Soul");
		case 121: return LOCTEXT("Set121", "Blackfire Shivering Shrouded Soul");
		case 122: return LOCTEXT("Set122", "Blackfire Stinging Darkened Mind");
		case 123: return LOCTEXT("Set123", "Blackfire Sparking Darkened Mind");
		case 124: return LOCTEXT("Set124", "Blackfire Smoldering Darkened Mind");
		case 125: return LOCTEXT("Set125", "Blackfire Shivering Darkened Mind");
		case 126: return LOCTEXT("Set126", "Blackfire Stinging Clouded Spirit");
		case 127: return LOCTEXT("Set127", "Blackfire Sparking Clouded Spirit");
		case 128: return LOCTEXT("Set128", "Blackfire Smoldering Clouded Spirit");
		case 129: return LOCTEXT("Set129", "Blackfire Shivering Clouded Spirit");
		case 130: return LOCTEXT("Set130", "Shimmering Shadows");
		default: return FText::GetEmpty();
		}
	}

	FText Ratings(const FAcItemDetailExtras& Extras)
	{
		// ShowRatings' order and words (0x4AF400): the index into AcItemDetailRating and its label.
		struct FLabel
		{
			int32 Index;
			FText Label;
		};
		const FLabel Order[] = {
			{AC_ITEM_DETAIL_RATING_DAMAGE, LOCTEXT("RatingDam", "Dam")},
			{AC_ITEM_DETAIL_RATING_DAMAGE_RESIST, LOCTEXT("RatingDamResist", "Dam Resist")},
			{AC_ITEM_DETAIL_RATING_CRIT, LOCTEXT("RatingCrit", "Crit")},
			{AC_ITEM_DETAIL_RATING_CRIT_DAMAGE, LOCTEXT("RatingCritDam", "Crit Dam")},
			{AC_ITEM_DETAIL_RATING_CRIT_RESIST, LOCTEXT("RatingCritResist", "Crit Resist")},
			{AC_ITEM_DETAIL_RATING_CRIT_DAMAGE_RESIST, LOCTEXT("RatingCritDamResist", "Crit Dam Resist")},
			{AC_ITEM_DETAIL_RATING_OVERPOWER, LOCTEXT("RatingOverpower", "Overpower%")},
			{AC_ITEM_DETAIL_RATING_OVERPOWER_REDUCTION, LOCTEXT("RatingOverpowerReduction", "Overpower Reduction%")},
			{AC_ITEM_DETAIL_RATING_PK_DAMAGE, LOCTEXT("RatingPkDam", "PK Dam")},
			{AC_ITEM_DETAIL_RATING_PK_DAMAGE_RESIST, LOCTEXT("RatingPkDamResist", "PK Dam Resist")},
			{AC_ITEM_DETAIL_RATING_HEAL_BOOST, LOCTEXT("RatingHealBoost", "Heal Boost")},
			{AC_ITEM_DETAIL_RATING_NETHER_RESIST, LOCTEXT("RatingNetherResist", "Nether Resist")},
			{AC_ITEM_DETAIL_RATING_LIFE_RESIST, LOCTEXT("RatingLifeResist", "Life Resist")},
		};
		TArray<FText> Parts;
		for (const FLabel& Entry : Order)
		{
			// Retail prints a rating only when it is above zero.
			if (Extras.HasRating(Entry.Index) && Extras.Ratings[Entry.Index] > 0)
			{
				Parts.Add(FText::Format(LOCTEXT("RatingPart", "{0} {1}"), Entry.Label, FText::AsNumber(Extras.Ratings[Entry.Index])));
			}
		}
		return Parts.IsEmpty() ? FText::GetEmpty() : FText::Join(LOCTEXT("RatingSeparator", ", "), Parts);
	}

	FText ManaCostPerSeconds(int32 Seconds)
	{
		return FText::Format(LOCTEXT("ManaCostPerSeconds", "1 point per {0} {0}|plural(one=second,other=seconds)"), Seconds);
	}

	FText ImbueWords(uint32 ImbuedEffects)
	{
		// ShowSpecialProperties' bit tests, in its order (0x4B0E2B-0x4B0F6C).
		struct FWord
		{
			uint32 Bit;
			FText Word;
		};
		const FWord Words[] = {
			{0x1u, LOCTEXT("ImbueCriticalStrike", "Critical Strike")},
			{0x2u, LOCTEXT("ImbueCripplingBlow", "Crippling Blow")},
			{0x4u, LOCTEXT("ImbueArmorRending", "Armor Rending")},
			{0x8u, LOCTEXT("ImbueSlashRending", "Slash Rending")},
			{0x10u, LOCTEXT("ImbuePierceRending", "Pierce Rending")},
			{0x20u, LOCTEXT("ImbueBludgeonRending", "Bludgeon Rending")},
			{0x40u, LOCTEXT("ImbueAcidRending", "Acid Rending")},
			{0x4000u, LOCTEXT("ImbueNetherRending", "Nether Rending")},
			{0x80u, LOCTEXT("ImbueColdRending", "Cold Rending")},
			{0x100u, LOCTEXT("ImbueLightningRending", "Lightning Rending")},
			{0x200u, LOCTEXT("ImbueFireRending", "Fire Rending")},
			{0x400u, LOCTEXT("ImbueMeleeDefense", "+1 Melee Defense")},
			{0x800u, LOCTEXT("ImbueMissileDefense", "+1 Missile Defense")},
			{0x1000u, LOCTEXT("ImbueMagicDefense", "+1 Magic Defense")},
			{0x80000000u, LOCTEXT("ImbuePhantasmal", "Phantasmal")},
		};
		TArray<FText> Parts;
		for (const FWord& Entry : Words)
		{
			if ((ImbuedEffects & Entry.Bit) != 0u)
			{
				Parts.Add(Entry.Word);
			}
		}
		return Parts.IsEmpty() ? FText::GetEmpty() : FText::Join(LOCTEXT("ImbueSeparator", ", "), Parts);
	}

	FText Properties(const FAcItemDetailExtras& Extras, bool bIncludeCannotBeSold)
	{
		TArray<FText> Parts;
		const FAcItemExamine& Examine = Extras.Examine;
		if (Examine.Has(AC_ITEM_EXAMINE_SLAYER))
		{
			Parts.Add(FText::FromString(Examine.Slayer));
		}
		if ((Examine.Special & AC_ITEM_EXAMINE_MULTI_STRIKE) != 0)
		{
			Parts.Add(LOCTEXT("PropertyMultiStrike", "Multi-Strike"));
		}
		if ((Examine.Special & AC_ITEM_EXAMINE_MAGIC_ABSORBING) != 0)
		{
			Parts.Add(LOCTEXT("PropertyMagicAbsorbing", "Magic Absorbing"));
		}
		if (Extras.HasItemFlag(AC_ITEM_DETAIL_ITEM_UNENCHANTABLE))
		{
			Parts.Add(LOCTEXT("PropertyUnenchantable", "Unenchantable"));
		}
		if (Extras.Has(AC_ITEM_DETAIL_EXTRA_ATTUNED) && Extras.Attuned >= 1 && Extras.Attuned <= 2)
		{
			Parts.Add(LOCTEXT("PropertyAttuned", "Attuned"));
		}
		if (Extras.Has(AC_ITEM_DETAIL_EXTRA_BONDED))
		{
			switch (Extras.Bonded)
			{
			case 1: Parts.Add(LOCTEXT("PropertyBonded", "Bonded")); break;
			case -1: Parts.Add(LOCTEXT("PropertyDroppedOnDeath", "Dropped on Death")); break;
			case -2: Parts.Add(LOCTEXT("PropertyDestroyedOnDeath", "Destroyed on Death")); break;
			default: break;
			}
		}
		if (Extras.HasItemFlag(AC_ITEM_DETAIL_ITEM_RETAINED))
		{
			Parts.Add(LOCTEXT("PropertyRetained", "Retained"));
		}
		if ((Examine.Special & AC_ITEM_EXAMINE_CRUSHING_BLOW) != 0)
		{
			Parts.Add(LOCTEXT("PropertyCrushingBlow", "Crushing Blow"));
		}
		if ((Examine.Special & AC_ITEM_EXAMINE_BITING_STRIKE) != 0)
		{
			Parts.Add(LOCTEXT("PropertyBitingStrike", "Biting Strike"));
		}
		if ((Examine.Special & AC_ITEM_EXAMINE_ARMOR_CLEAVING) != 0)
		{
			Parts.Add(LOCTEXT("PropertyArmorCleaving", "Armor Cleaving"));
		}
		if ((Examine.Special & AC_ITEM_EXAMINE_RESISTANCE_CLEAVING) != 0)
		{
			Parts.Add(FText::Format(LOCTEXT("PropertyResistanceCleaving", "Resistance Cleaving: {0}"),
				AcInventoryHelpers::DamageTypeLabel(Examine.ResistanceType)));
		}
		if ((Examine.Special & AC_ITEM_EXAMINE_CAST_ON_STRIKE) != 0)
		{
			Parts.Add(LOCTEXT("PropertyCastOnStrike", "Cast on Strike"));
		}
		if (Extras.HasItemFlag(AC_ITEM_DETAIL_ITEM_IVORYABLE))
		{
			Parts.Add(LOCTEXT("PropertyIvoryable", "Ivoryable"));
		}
		if (Extras.HasItemFlag(AC_ITEM_DETAIL_ITEM_DYEABLE))
		{
			Parts.Add(LOCTEXT("PropertyDyeable", "Dyeable"));
		}
		if (Extras.Has(AC_ITEM_DETAIL_EXTRA_RARE_ID) && Extras.RareId > 0)
		{
			Parts.Add(FText::Format(LOCTEXT("PropertyRare", "Rare #{0}"), FText::AsNumber(Extras.RareId)));
		}
		if (bIncludeCannotBeSold && Extras.HasItemFlag(AC_ITEM_DETAIL_ITEM_CANNOT_BE_SOLD))
		{
			Parts.Add(LOCTEXT("PropertyCannotBeSold", "Cannot be sold"));
		}
		return Parts.IsEmpty() ? FText::GetEmpty() : FText::Join(LOCTEXT("PropertySeparator", ", "), Parts);
	}
}

#undef LOCTEXT_NAMESPACE
