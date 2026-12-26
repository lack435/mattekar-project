#include "AcRetailCharacterText.h"

#include "AcBookCodePage.h"
#include "AcCore/AcPlayerDescription.h"
#include "AcCore/AcUiStrings.h"
#include "AcOriginalViewUiAppearance.h"
#include "Internationalization/Text.h"

#include <ctime>

namespace AcRetailCharacter
{
	int32 ApplyVitaeToRawValue(int32 Raw, float VitaeMultiplier)
	{
		if (VitaeMultiplier > 0.0f && VitaeMultiplier < 1.0f)
		{
			return static_cast<int32>(static_cast<double>(static_cast<float>(Raw) * VitaeMultiplier) + 0.5);
		}
		return Raw;
	}

	TOptional<uint32> StatValueColor(int32 Effective, int32 Raw, float VitaeMultiplier)
	{
		const int32 Reference = ApplyVitaeToRawValue(Raw, VitaeMultiplier);
		if (Effective == Reference)
		{
			return {};
		}
		return Effective > Reference ? 0xFF00FF00u : 0xFFFF0000u;
	}

	uint32 SelectAdvancementFooter(IAcOriginalViewRetailWindow& Window, bool bHasSelection, bool bIsTrainedSkill)
	{
		const uint32 State = !bHasSelection ? 0x10000011u : bIsTrainedSkill ? 0x10000013u : 0x10000012u;
		Window.SetState(0x10000226, State);
		if (bHasSelection && bIsTrainedSkill)
		{
			// The inherited label and added meter share read order 2. Keep the fill behind both labels.
			Window.SetChildZLevel(0x10000247, 0x10000247, 1);
		}
		return !bHasSelection ? 0x10000240u : bIsTrainedSkill ? 0x10000247u : 0x10000241u;
	}

	void UpdateTrainingFooter(IAcOriginalViewRetailWindow& Window, const IAcOriginalViewUiAppearance& Appearance,
		uint32 Footer, const FString& Name, int32 Cost, int32 AvailableCredits, bool bCanTrain)
	{
		Window.SetChildText(Footer, 0x1000024E, Name);
		Window.SetChildTextColors(Footer, 0x1000024E, {});
		Window.SetChildText(Footer, 0x10000242, Appearance.FormatRetailText(TextTable,
			"ID_StatManagement_Footer_SkillCreditsToRaiseLabel", {}));
		Window.SetChildText(Footer, 0x10000243, FString::FromInt(Cost));
		Window.SetChildText(Footer, 0x10000244, Appearance.FormatRetailText(TextTable,
			"ID_StatManagement_Footer_SkillCreditsLabel", {}));
		Window.SetChildText(Footer, 0x10000245, FString::FromInt(AvailableCredits));
		Window.SetChildGhosted(Footer, 0x10000246, !bCanTrain);
		Window.SetChildVisible(Footer, 0x100005EB, false);
	}

	void UpdateRaiseTitle(IAcOriginalViewRetailWindow& Window, uint32 Footer, const FString& Name,
		int32 Effective, TOptional<int32> Raw, TOptional<int32> Current, float VitaeMultiplier)
	{
		FString Title = Current ? FString::Printf(TEXT("%s: %d/%d"), *Name, *Current, Effective)
			: FString::Printf(TEXT("%s: %d"), *Name, Effective);
		TArray<FAcRetailTextColorRange> Colors;
		const auto AppendModifier = [&](int64 Delta, uint32 Color, bool bShowPlus)
		{
			const int32 Start = Title.Len();
			Title += Delta > 0 && bShowPlus ? FString::Printf(TEXT(" (+%lld)"), Delta)
				: FString::Printf(TEXT(" (%lld)"), Delta);
			Colors.Add({Start, Title.Len() - Start, Color});
		};
		if (Raw)
		{
			const int64 Vitae = static_cast<int64>(ApplyVitaeToRawValue(*Raw, VitaeMultiplier)) - *Raw;
			if (Vitae < 0)
			{
				AppendModifier(Vitae, 0xFF7FFFFFu, false);
			}
			const int64 Modifier = static_cast<int64>(Effective) - Vitae - *Raw;
			if (Modifier)
			{
				AppendModifier(Modifier, Modifier > 0 ? 0xFF00FF00u : 0xFFFF0000u, true);
			}
		}
		Window.SetChildText(Footer, 0x1000024E, Title);
		Window.SetChildTextColors(Footer, 0x1000024E, Colors);
	}

	void UpdateIdentityHeader(IAcOriginalViewRetailWindow& Window, const IAcOriginalViewUiAppearance& Appearance,
		const FString& FallbackName, const AcCore::FPlayerDescriptionQualities* Qualities)
	{
		FString Name = FallbackName;
		if (Qualities)
		{
			const auto& Integers = Qualities->Properties.Integers.Entries;
			const auto Number = [&](uint32 Property)
			{
				const auto Found = Integers.find(Property);
				return Found == Integers.end() ? 0u : static_cast<uint32>(Found->second);
			};
			const auto& Strings = Qualities->Properties.Strings.Entries;
			if (const auto PlayerName = Strings.find(1); PlayerName != Strings.end())
			{
				Name = AcBookCodePage::Decode(PlayerName->second.Text);
			}
			const FString Rank = Appearance.FindRetailRankTitle(Number(30), Number(188), Number(113));
			if (!Rank.IsEmpty() && !Name.IsEmpty())
			{
				Name = Rank + TEXT(" ") + Name;
			}
			FString Origin = Appearance.FindRetailHeritageAndGender(Number(188), Number(113));
			if (const auto Template = Strings.find(5); Template != Strings.end())
			{
				if (!Origin.IsEmpty())
				{
					Origin += TEXT(" ");
				}
				Origin += AcBookCodePage::Decode(Template->second.Text);
			}
			const uint32 PkStatus = Number(134);
			const char* PkLabel = PkStatus == 4 ? "ID_StatManagement_Header_PKStatus_PK"
				: PkStatus == 64 ? "ID_StatManagement_Header_PKStatus_PKL" : "ID_StatManagement_Header_PKStatus_NPK";
			Window.SetText(0x10000232, Origin);
			Window.SetText(0x10000233, Appearance.FormatRetailText(TextTable, PkLabel, {}));
		}
		Window.SetText(0x10000231, Name);
	}

	void UpdateExperienceHeader(IAcOriginalViewRetailWindow& Window, const IAcOriginalViewUiAppearance& Appearance,
		int32 Level, int64 Experience, TConstArrayView<int64> Thresholds, const AcCore::FPlayerDescriptionQualities* Qualities)
	{
		static const uint32 TotalExperience = AcCore::HashUiStringToken("TOTAL_EXPERIENCE");
		static const uint32 ExperienceToLevel = AcCore::HashUiStringToken("EXPERIENCE_TO_LEVEL");
		Window.SetText(0x1000023B, FString::FromInt(Level));
		Window.SetText(0x10000235, Appearance.FormatRetailText(TextTable, "ID_StatManagement_Header_TotalXPValue",
			{{TotalExperience, FText::AsNumber(Experience).ToString()}}));

		FString RemainingText;
		float Meter = 0.0f;
		if (Level > 0 && Thresholds.IsValidIndex(Level) && Thresholds[Level] >= 0 && Experience >= 0)
		{
			const int64 Current = Thresholds[Level];
			const int64 Next = Thresholds[FMath::Min(Level + 1, Thresholds.Num() - 1)];
			if (Next >= Current)
			{
				const int64 Remaining = Next - Experience;
				RemainingText = Remaining == 0
					? Appearance.FormatRetailText(TextTable, "ID_StatManagement_Header_XPToLevelMeterInfinity", {})
					: Appearance.FormatRetailText(TextTable, "ID_StatManagement_Header_XPToLevelMeterValue",
						{{ExperienceToLevel, FText::AsNumber(Remaining).ToString()}});
				if (Next > Current)
				{
					Meter = static_cast<float>(FMath::Clamp(static_cast<double>(Experience - Current) / (Next - Current), 0.0, 1.0));
				}
			}
		}
		Window.SetText(0x10000238, RemainingText);
		Window.SetMeterValue(0x10000236, Meter);

		const auto ReadLuminance = [Qualities](uint32 Property) -> int64
		{
			if (Qualities)
			{
				const auto& Integers = Qualities->Properties.LongIntegers.Entries;
				if (const auto Found = Integers.find(Property); Found != Integers.end())
				{
					return Found->second;
				}
			}
			return 0;
		};
		const int64 MaximumLuminance = ReadLuminance(7);
		const bool bShowLuminance = Level >= 200 && MaximumLuminance != 0;
		Window.SetVisible(0x100005C5, bShowLuminance);
		Window.SetVisible(0x100005C6, bShowLuminance);
		if (bShowLuminance)
		{
			Window.SetText(0x100005C5, TEXT("Luminance:"));
			Window.SetText(0x100005C6, FText::AsNumber(ReadLuminance(6)).ToString()
				+ TEXT(" / ") + FText::AsNumber(MaximumLuminance).ToString());
		}
	}

	FString FormatBirthDate(int32 UnixTime)
	{
		const std::time_t Time = UnixTime;
		std::tm LocalTime{};
#if PLATFORM_WINDOWS
		if (localtime_s(&LocalTime, &Time) != 0)
#else
		if (!localtime_r(&Time, &LocalTime))
#endif
		{
			return {};
		}
		const int32 Hour = LocalTime.tm_hour % 12;
		return FString::Printf(TEXT("%d/%d/%d %d:%02d:%02d %s"), LocalTime.tm_mon + 1, LocalTime.tm_mday,
			LocalTime.tm_year + 1900, Hour ? Hour : 12, LocalTime.tm_min, LocalTime.tm_sec,
			LocalTime.tm_hour < 12 ? TEXT("AM") : TEXT("PM"));
	}

	FString FormatTimePlayed(int32 Seconds)
	{
		constexpr int32 Day = 24 * 60 * 60;
		constexpr int32 Hour = 60 * 60;
		constexpr int32 Minute = 60;
		const int32 Duration = FMath::Max(Seconds, 0);
		const int32 Counts[] = {Duration / Day, Duration % Day / Hour, Duration % Hour / Minute, Duration % Minute};
		const TCHAR* const Units[] = {TEXT("day"), TEXT("hour"), TEXT("minute"), TEXT("second")};
		TArray<FString, TInlineAllocator<4>> Parts;
		for (int32 Index = 0; Index < UE_ARRAY_COUNT(Counts); ++Index)
		{
			if (Counts[Index] || (Index == UE_ARRAY_COUNT(Counts) - 1 && Parts.IsEmpty()))
			{
				Parts.Add(FString::Printf(TEXT("%d %s%s"), Counts[Index], Units[Index], Counts[Index] == 1 ? TEXT("") : TEXT("s")));
			}
		}
		return FString::Join(Parts, TEXT(" "));
	}

	static FString ResolveRank(uint64 Value, const uint32 (&Limits)[5])
	{
		constexpr const TCHAR* Ranks[] = {TEXT("None"), TEXT("Poor"), TEXT("Mediocre"), TEXT("Hardy"),
			TEXT("Resilient"), TEXT("Indomitable")};
		int32 Rank = 0;
		while (Rank < UE_ARRAY_COUNT(Limits) && Value > Limits[Rank])
		{
			++Rank;
		}
		return Ranks[Rank];
	}

	FString ResistanceRank(uint64 Strength, uint64 Endurance)
	{
		constexpr uint32 ResistanceLimits[] = {200, 260, 320, 380, 440};
		return ResolveRank(Strength + Endurance, ResistanceLimits);
	}

	FString RegenerationRank(uint64 Strength, uint64 Endurance)
	{
		constexpr uint32 RecoveryLimits[] = {200, 346, 470, 580, 690};
		return ResolveRank(Strength + 2u * Endurance, RecoveryLimits);
	}

	static int32 ReadInteger(const AcCore::FPlayerDescriptionQualities& Qualities, uint32 Property, int32 Default = 0)
	{
		const auto& Integers = Qualities.Properties.Integers.Entries;
		const auto Value = Integers.find(Property);
		return Value == Integers.end() ? Default : Value->second;
	}

	FString SocietyRankName(int32 Standing)
	{
		// CharExamineUI::SetAppraiseInfo's bands (2015 client, 0x4B53F0): " ~ Initiate" 1-100 ... " ~ Master"
		// 1001-1500; outside them retail names the society alone.
		static constexpr struct
		{
			int32 Highest;
			const TCHAR* Name;
		} Bands[] = {{100, TEXT("Initiate")}, {300, TEXT("Adept")}, {600, TEXT("Knight")}, {1000, TEXT("Lord")},
			{1500, TEXT("Master")}};
		if (Standing < 1)
		{
			return {};
		}
		for (const auto& Band : Bands)
		{
			if (Standing <= Band.Highest)
			{
				return Band.Name;
			}
		}
		return {};
	}

	bool FindSociety(int32 Membership, FAcSociety& OutSociety)
	{
		// The order retail tests int 281's bits in, and the standing each society keeps.
		static constexpr FAcSociety Societies[] = {{1, 287, TEXT("Celestial Hand")}, {2, 288, TEXT("Eldrytch Web")},
			{4, 289, TEXT("Radiant Blood")}};
		for (const FAcSociety& Society : Societies)
		{
			if (Membership & Society.Bit)
			{
				OutSociety = Society;
				return true;
			}
		}
		return false;
	}

	static void ReadSociety(const AcCore::FPlayerDescriptionQualities& Qualities, FAcCharacterInformation& Info)
	{
		FAcSociety Society;
		if (FindSociety(ReadInteger(Qualities, SocietyMembershipProperty), Society))
		{
			Info.SocietyName = Society.Name;
			Info.SocietyStanding = FMath::Max(ReadInteger(Qualities, Society.StandingProperty), 0);
			Info.SocietyRank = SocietyRankName(Info.SocietyStanding);
		}
	}

	FString MasteryName(uint32 Property, int32 Mastery)
	{
		if (Mastery <= 0)
		{
			return {};
		}
		constexpr const TCHAR* Unknown = TEXT("Unknown");
		constexpr const TCHAR* Melee[] = {TEXT("Unarmed Weapons"), TEXT("Swords"), TEXT("Axes"), TEXT("Maces"),
			TEXT("Spears"), TEXT("Daggers"), TEXT("Staves"), Unknown, Unknown, Unknown, TEXT("Two Handed Weapons")};
		constexpr const TCHAR* Ranged[] = {TEXT("Bows"), TEXT("Crossbows"), TEXT("Thrown Weapons"), Unknown,
			TEXT("Magical Spells")};
		constexpr const TCHAR* Summoning[] = {TEXT("Primalist"), TEXT("Necromancer"), TEXT("Naturalist")};
		auto Lookup = [&](int32 First, TConstArrayView<const TCHAR*> Names) -> FString
		{
			const int32 Index = Mastery - First;
			return Names.IsValidIndex(Index) ? Names[Index] : Unknown;
		};
		switch (Property)
		{
		case 354: return Lookup(1, Melee);
		case 355: return Lookup(8, Ranged);
		case 362: return Lookup(1, Summoning);
		default: return Unknown;
		}
	}

	FAcCharacterInformation ReadInformation(const AcCore::FPlayerDescriptionQualities& Qualities,
		int32 Weight, int32 Capacity)
	{
		FAcCharacterInformation Info;
		const auto& Integers = Qualities.Properties.Integers.Entries;
		if (const auto Birth = Integers.find(98); Birth != Integers.end())
		{
			Info.BirthDate = FormatBirthDate(Birth->second);
		}
		if (const auto Played = Integers.find(125); Played != Integers.end())
		{
			Info.TimePlayed = FormatTimePlayed(Played->second);
		}
		Info.Deaths = FMath::Max(ReadInteger(Qualities, 43), 0);
		Info.EnlightenmentTiers = FMath::Max(ReadInteger(Qualities, 390), 0);

		const auto& Attributes = Qualities.Attributes.Attributes;
		const uint64 Strength = static_cast<uint64>(Attributes[0].InitialLevel) + Attributes[0].Ranks;
		const uint64 Endurance = static_cast<uint64>(Attributes[1].InitialLevel) + Attributes[1].Ranks;
		Info.ResistanceRank = ResistanceRank(Strength, Endurance);
		Info.RegenerationRank = RegenerationRank(Strength, Endurance);

		// FPlayerDescriptionAttributes order is Strength, Endurance, Quickness, Coordination, Focus, Self.
		Info.InnateStrength = static_cast<int32>(Attributes[0].InitialLevel);
		Info.InnateEndurance = static_cast<int32>(Attributes[1].InitialLevel);
		Info.InnateQuickness = static_cast<int32>(Attributes[2].InitialLevel);
		Info.InnateCoordination = static_cast<int32>(Attributes[3].InitialLevel);
		Info.InnateFocus = static_cast<int32>(Attributes[4].InitialLevel);
		Info.InnateSelf = static_cast<int32>(Attributes[5].InitialLevel);

		Info.ChessRating = ReadInteger(Qualities, 181, 1400);
		Info.FishingSkill = ReadInteger(Qualities, 192);
		Info.MeleeMastery = MasteryName(354, ReadInteger(Qualities, 354));
		Info.RangedMastery = MasteryName(355, ReadInteger(Qualities, 355));
		Info.SummoningMastery = MasteryName(362, ReadInteger(Qualities, 362));

		Info.BurdenWeight = Weight;
		Info.BurdenCapacity = Capacity;
		if (Capacity > 0 && Weight > Capacity)
		{
			const double Load = static_cast<double>(Weight) / Capacity;
			Info.BurdenPenalty = 100 - 10 * FMath::TruncToInt(FMath::Clamp(2.0 - Load, 0.0, 1.0) * 10.0);
		}
		Info.BurdenAugmentations = FMath::Clamp(ReadInteger(Qualities, 230), 0, 5);
		ReadSociety(Qualities, Info);
		return Info;
	}

	static void AppendMasteries(FString& Document, const FAcCharacterInformation& Info,
		const IAcOriginalViewUiAppearance& Appearance)
	{
		const auto Append = [&](const char* Row, const FString& Mastery)
		{
			if (!Mastery.IsEmpty())
			{
				Document += Appearance.FormatRetailText(TextTable, Row,
					{{AcCore::HashUiStringToken("MASTERY"), Mastery}});
			}
		};
		Append("ID_CharacterInfo_Mastery_Melee", Info.MeleeMastery);
		Append("ID_CharacterInfo_Mastery_Ranged", Info.RangedMastery);
		Append("ID_CharacterInfo_Mastery_Summoning", Info.SummoningMastery);
	}

	static void AppendBurden(FString& Document, const FAcCharacterInformation& Info,
		const IAcOriginalViewUiAppearance& Appearance)
	{
		if (Info.BurdenCapacity > 0)
		{
			if (Info.BurdenWeight > Info.BurdenCapacity)
			{
				Document += Appearance.FormatRetailText(TextTable, "ID_CharacterInfo_Load_Burdened", {
					{AcCore::HashUiStringToken("BURDEN"), FText::AsNumber(Info.BurdenWeight - Info.BurdenCapacity).ToString()},
					{AcCore::HashUiStringToken("PENALTY"), FText::AsNumber(Info.BurdenPenalty).ToString()},
				});
			}
			else
			{
				Document += Appearance.FormatRetailText(TextTable, "ID_CharacterInfo_Load_None", {});
			}
		}
		if (Info.BurdenAugmentations > 0)
		{
			Document += Appearance.FormatRetailText(TextTable, "ID_CharacterInfo_Load_Augmentations", {
				{AcCore::HashUiStringToken("NUM_AUGMENTATIONS"), FString::FromInt(Info.BurdenAugmentations)},
				{AcCore::HashUiStringToken("ADDITIONAL_LOAD"), FString::FromInt(20 * Info.BurdenAugmentations)},
			});
		}
	}

	static void AppendAugmentations(FString& Document, const AcCore::FPlayerDescriptionQualities& Qualities,
		const IAcOriginalViewUiAppearance& Appearance)
	{
		struct FReportRow
		{
			uint32 Property;
			const char* Text;
			int32 ValuePerRank = 1;
			const char* SpecializedText = nullptr;
		};
		// The lower report uses this order and the same count variable for both kinds of augmentation.
		constexpr FReportRow Rows[] = {
			{333, "ID_CharacterInfo_Luminance_Base_Damage", 1, "ID_CharacterInfo_Luminance_Spec_Damage"},
			{334, "ID_CharacterInfo_Luminance_Base_Reduction", 1, "ID_CharacterInfo_Luminance_Spec_Reduction"},
			{335, "ID_CharacterInfo_Luminance_Base_Crit_Damage", 1, "ID_CharacterInfo_Luminance_Spec_Crit_Damage"},
			{336, "ID_CharacterInfo_Luminance_Base_Crit_Reduction", 1, "ID_CharacterInfo_Luminance_Spec_Crit_Reduction"},
			{338, "ID_CharacterInfo_Luminance_Base_Surge_Chance"},
			{339, "ID_CharacterInfo_Luminance_Base_Mana_Use", 5},
			{340, "ID_CharacterInfo_Luminance_Base_Mana_Gain", 5},
			{342, "ID_CharacterInfo_Luminance_Base_Healing"},
			{343, "ID_CharacterInfo_Luminance_Base_Skilled_Craft"},
			{344, "ID_CharacterInfo_Luminance_Spec_Skilled_Spec", 2},
			{365, "ID_CharacterInfo_Luminance_Base_All_Skills"},
			{218, "ID_CharacterInfo_Augmentation_Attribute_Strength"},
			{219, "ID_CharacterInfo_Augmentation_Attribute_Endurance"},
			{220, "ID_CharacterInfo_Augmentation_Attribute_Coordination"},
			{221, "ID_CharacterInfo_Augmentation_Attribute_Quickness"},
			{222, "ID_CharacterInfo_Augmentation_Attribute_Focus"},
			{223, "ID_CharacterInfo_Augmentation_Attribute_Self"},
			{240, "ID_CharacterInfo_Augmentation_Resist_Slash"},
			{241, "ID_CharacterInfo_Augmentation_Resist_Pierce"},
			{242, "ID_CharacterInfo_Augmentation_Resist_Blunt"},
			{243, "ID_CharacterInfo_Augmentation_Resist_Acid"},
			{327, "ID_CharacterInfo_Augmentation_Resist_Nether"},
			{244, "ID_CharacterInfo_Augmentation_Resist_Fire"},
			{245, "ID_CharacterInfo_Augmentation_Resist_Frost"},
			{246, "ID_CharacterInfo_Augmentation_Resist_Lightning"},
			{224, "ID_CharacterInfo_Augmentation_Spec_Salvaging", 0},
			{225, "ID_CharacterInfo_Augmentation_Spec_ItemTinkering", 0},
			{226, "ID_CharacterInfo_Augmentation_Spec_ArmorTinkering", 0},
			{227, "ID_CharacterInfo_Augmentation_Spec_MagicItemTinkering", 0},
			{228, "ID_CharacterInfo_Augmentation_Spec_WeaponTinkering", 0},
			{293, "ID_CharacterInfo_Augmentation_Spec_Gearcraft", 0},
			{229, "ID_CharacterInfo_Augmentation_ExtraPackSlot", 0},
			{230, "ID_CharacterInfo_Augmentation_IncreasedCarryingCapacity"},
			{231, "ID_CharacterInfo_Augmentation_LessDeathItemLoss"},
			{232, "ID_CharacterInfo_Augmentation_SpellsRemainPastDeath", 0},
			{233, "ID_CharacterInfo_Augmentation_CriticalDefense", 0},
			{234, "ID_CharacterInfo_Augmentation_BonusXP", 0},
			{235, "ID_CharacterInfo_Augmentation_BonusSalvage"},
			{236, "ID_CharacterInfo_Augmentation_BonusImbueChance", 0},
			{237, "ID_CharacterInfo_Augmentation_FasterRegen"},
			{238, "ID_CharacterInfo_Augmentation_IncreasedSpellDuration"},
			{294, "ID_CharacterInfo_Augmentation_Infused_CreatureMagic"},
			{295, "ID_CharacterInfo_Augmentation_Infused_ItemMagic"},
			{296, "ID_CharacterInfo_Augmentation_Infused_LifeMagic"},
			{297, "ID_CharacterInfo_Augmentation_Infused_WarMagic"},
			{328, "ID_CharacterInfo_Augmentation_Infused_VoidMagic"},
			{300, "ID_CharacterInfo_Augmentation_SkilledMelee"},
			{301, "ID_CharacterInfo_Augmentation_SkilledMissile"},
			{302, "ID_CharacterInfo_Augmentation_SkilledMagic"},
			{309, "ID_CharacterInfo_Augmentation_DamageBonus"},
			{310, "ID_CharacterInfo_Augmentation_DamageResist"},
			{298, "ID_CharacterInfo_Augmentation_CriticalExpertise", 0},
			{299, "ID_CharacterInfo_Augmentation_CriticalPower", 0},
			{326, "ID_CharacterInfo_Augmentation_JackOfAllTrades", 0},
		};
		constexpr int32 BaseRankLimit = 5;
		const auto Append = [&](const char* Text, int64 Count)
		{
			TMap<uint32, FString> Values;
			if (Count > 0)
			{
				Values.Add(AcCore::HashUiStringToken("NUM_AUGMENTATIONS"), FText::AsNumber(Count).ToString());
			}
			Document += Appearance.FormatRetailText(TextTable, Text, Values);
		};
		for (const FReportRow& Row : Rows)
		{
			const int32 Rank = ReadInteger(Qualities, Row.Property);
			if (Rank <= 0)
			{
				continue;
			}
			const int32 BaseRank = Row.SpecializedText ? FMath::Min(Rank, BaseRankLimit) : Rank;
			Append(Row.Text, static_cast<int64>(BaseRank) * Row.ValuePerRank);
			if (Row.SpecializedText && Rank > BaseRankLimit)
			{
				Append(Row.SpecializedText, Rank - BaseRankLimit);
			}
		}
	}

	TArray<FString> BuildInformation(const AcCore::FPlayerDescriptionQualities& Qualities,
		const IAcOriginalViewUiAppearance& Appearance, int32 Weight, int32 Capacity, const AcCore::FClientRuleProfile& Rules)
	{
		using AcCore::EServerFeature;
		const FAcCharacterInformation Info = ReadInformation(Qualities, Weight, Capacity);
		using AcCore::HashUiStringToken;
		const auto Localized = [&](const char* Row, const TMap<uint32, FString>& Values = {})
		{
			return Appearance.FormatRetailText(TextTable, Row, Values);
		};
		FString Document;
		if (Info.BirthDate.IsSet())
		{
			Document += Localized("ID_CharacterInfo_Birth", {{HashUiStringToken("DATE"), *Info.BirthDate}});
		}
		if (Info.TimePlayed.IsSet() && Rules.Supports(EServerFeature::CharacterTimes))
		{
			Document += Localized("ID_CharacterInfo_Played", {{HashUiStringToken("DURATION"), *Info.TimePlayed}});
		}
		constexpr const char* Deaths[] = {"ID_CharacterInfo_Deaths_None", "ID_CharacterInfo_Deaths_One",
			"ID_CharacterInfo_Deaths_Two", "ID_CharacterInfo_Deaths_Many"};
		Document += Localized(Deaths[FMath::Min(Info.Deaths, 3)], {{HashUiStringToken("DEATHS"), FText::AsNumber(Info.Deaths).ToString()}});
		if (Info.EnlightenmentTiers > 0)
		{
			Document += Localized("ID_CharacterInfo_Enlightenment_Tiers",
				{{HashUiStringToken("ENLIGHTENMENT"), FText::AsNumber(Info.EnlightenmentTiers).ToString()}});
		}
		Document += TEXT("\n");

		Document += Localized("ID_CharacterInfo_Resists", {
			{HashUiStringToken("RESIST"), Info.ResistanceRank},
			{HashUiStringToken("REGEN"), Info.RegenerationRank},
		});
		Document += TEXT("\n");
		const TMap<uint32, FString> Innate = {
			{HashUiStringToken("STRENGTH"), FText::AsNumber(Info.InnateStrength).ToString()},
			{HashUiStringToken("ENDURANCE"), FText::AsNumber(Info.InnateEndurance).ToString()},
			{HashUiStringToken("QUICKNESS"), FText::AsNumber(Info.InnateQuickness).ToString()},
			{HashUiStringToken("COORDINATION"), FText::AsNumber(Info.InnateCoordination).ToString()},
			{HashUiStringToken("FOCUS"), FText::AsNumber(Info.InnateFocus).ToString()},
			{HashUiStringToken("SELF"), FText::AsNumber(Info.InnateSelf).ToString()},
		};
		Document += Localized("ID_CharacterInfo_Innates", Innate);
		Document += TEXT("\n");
		if (Rules.Supports(EServerFeature::Chess))
		{
			Document += Localized("ID_CharacterInfo_Chess", {{HashUiStringToken("CHESS"), FText::AsNumber(Info.ChessRating).ToString()}});
		}
		Document += Localized("ID_CharacterInfo_Fishing", {{HashUiStringToken("FISHING"), FText::AsNumber(Info.FishingSkill).ToString()}});
		Document += TEXT("\n");
		if (Rules.Supports(EServerFeature::LaterAdvancement))
		{
			AppendMasteries(Document, Info, Appearance);
			Document += Localized("ID_CharacterInfo_Luminance_Header");
			AppendAugmentations(Document, Qualities, Appearance);
			Document += TEXT("\n");
		}
		AppendBurden(Document, Info, Appearance);
		TArray<FString> Lines;
		Document.ParseIntoArray(Lines, TEXT("\n"), false);
		return Lines;
	}
}
