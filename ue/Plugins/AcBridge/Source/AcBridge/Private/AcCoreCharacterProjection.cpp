#include "AcCoreCharacterProjection.h"

#include "AcCore/AcCharacterAdvancement.h"
#include "AcCore/AcDatContainer.h"
#include "AcCore/AcShadowState.h"
#include "AcNativeCharacterData.h"
#include "AcOriginalViewUiLayout.h"
#include "Misc/Paths.h"
#include "ac_character_augmentation_properties.h"

#include <cmath>

bool AcLoadCoreCharacterTables(FAcCoreCharacterTables& OutTables)
{
	return AcLoadCoreCharacterTables(OutTables,
		FindOriginalViewDatDirectory(FPaths::ConvertRelativePathToFull(FPaths::ProjectDir())));
}

bool AcLoadCoreCharacterTables(FAcCoreCharacterTables& OutTables, const FString& Directory)
{
	AcCore::FDatContainer Portal;
	std::vector<uint8_t> SpellBytes;
	return !Directory.IsEmpty() && Portal.Open(*(Directory / TEXT("client_portal.dat"))) &&
		AcCore::LoadQualityTables(Portal, OutTables.Qualities) &&
		Portal.ReadBytes(AcCore::SpellTableDatId, SpellBytes) &&
		AcCore::DecodeSpellTable(SpellBytes.data(), SpellBytes.size(), OutTables.Spells);
}

template <typename IntegerType>
static IntegerType AcReadCharacterInteger(const std::map<uint32_t, IntegerType>& Entries, uint32 Key)
{
	const auto Entry = Entries.find(Key);
	return Entry == Entries.end() ? 0 : Entry->second;
}

static void AcAddCharacterSplit(uint32 Id, uint32 Effective, uint32 Neutral, uint32 Helpful,
	uint32 Harmful, TArray<FAcCharacterBuffSplitRecordState>& OutRecords)
{
	FAcCharacterBuffSplitRecordState& Record = OutRecords.AddDefaulted_GetRef();
	Record.Id = Id;
	Record.bValid = true;
	Record.NeutralValue = static_cast<int32>(FMath::Min<uint32>(Neutral, MAX_int32));
	Record.HelpfulDelta = static_cast<int32>(FMath::Clamp<int64>(
		static_cast<int64>(Helpful) - Neutral, MIN_int32, MAX_int32));
	Record.HarmfulDelta = static_cast<int32>(FMath::Clamp<int64>(
		static_cast<int64>(Harmful) - Neutral, MIN_int32, MAX_int32));
	Record.bExact = static_cast<int64>(Record.NeutralValue) + Record.HelpfulDelta + Record.HarmfulDelta == Effective;
}

static bool AcProjectCharacterQualities(const AcCore::FPlayerDescriptionQualities& Wire,
	const AcCore::FEnchantmentRegistry& Registry, const FAcCoreCharacterTables& Tables,
	FAcCharacterSnapshotState Character, FAcCharacterSnapshotState& OutCharacter,
	FAcCharacterBuffSplitState& OutSplit)
{
	const AcCore::FDerivedQualities Effective(Wire, Registry, Tables.Qualities);
	const auto NoSpell = [](const AcCore::FPlayerDescriptionEnchantment&) { return false; };
	const auto IsAttribute = [](const AcCore::FPlayerDescriptionEnchantment& Effect)
	{
		return (Effect.StatModifierType & static_cast<uint32>(AcCore::EEnchantmentQuality::Attribute)) != 0;
	};
	const AcCore::FEnchantmentRegistry NeutralRegistry = Registry.Filter(false, NoSpell);
	const AcCore::FEnchantmentRegistry NeutralSkillRegistry = Registry.Filter(false, IsAttribute);
	const AcCore::FDerivedQualities Neutral(Wire, NeutralRegistry, Tables.Qualities);
	const AcCore::FDerivedQualities NeutralSkill(Wire, NeutralSkillRegistry, Tables.Qualities);
	bool bKnownSpells = true;
	const auto FilterSide = [&](bool bHelpful, bool bSkill)
	{
		return Registry.Filter(!bHelpful, [&](const AcCore::FPlayerDescriptionEnchantment& Effect)
		{
			const auto Spell = Tables.Spells.find(Effect.EnchantmentId & 0xFFFFu);
			if (Spell == Tables.Spells.end())
			{
				bKnownSpells = false;
				return false;
			}
			const bool bSpellHelpful = (Spell->second.Flags & 0x04u) != 0;
			return (bSkill && IsAttribute(Effect)) || bSpellHelpful == bHelpful;
		});
	};
	const AcCore::FEnchantmentRegistry HelpfulRegistry = FilterSide(true, false);
	const AcCore::FEnchantmentRegistry HarmfulRegistry = FilterSide(false, false);
	const AcCore::FEnchantmentRegistry HelpfulSkillRegistry = FilterSide(true, true);
	const AcCore::FEnchantmentRegistry HarmfulSkillRegistry = FilterSide(false, true);
	const AcCore::FDerivedQualities Helpful(Wire, HelpfulRegistry, Tables.Qualities);
	const AcCore::FDerivedQualities Harmful(Wire, HarmfulRegistry, Tables.Qualities);
	const AcCore::FDerivedQualities HelpfulSkill(Wire, HelpfulSkillRegistry, Tables.Qualities);
	const AcCore::FDerivedQualities HarmfulSkill(Wire, HarmfulSkillRegistry, Tables.Qualities);

	Character.bFromCore = true;
	const auto& Integers = Wire.Properties.Integers.Entries;
	const auto& LongIntegers = Wire.Properties.LongIntegers.Entries;
	Character.TotalXp = AcReadCharacterInteger(LongIntegers, 1);
	Character.AvailableXp = AcReadCharacterInteger(LongIntegers, 2);
	Character.AvailableSkillCredits = AcReadCharacterInteger(Integers, 24);
	Character.Level = AcReadCharacterInteger(Integers, 25);
	const FAcCharacterVitae SeedVitae = Character.Vitae;
	const float Vitae = Registry.GetVitaeValue();
	// Keep the retail bridge's quote when the projected penalty agrees with it.
	Character.Vitae = FAcCharacterVitae::FromBridge(Vitae > 0.0f && Vitae < 1.0f, Vitae, 0, 0);
	if (Character.Vitae.bPresent && Character.Vitae.PercentLost == SeedVitae.PercentLost)
	{
		Character.Vitae.XpToNextPercent = SeedVitae.XpToNextPercent;
	}

	FAcCharacterBuffSplitState Split;
	Split.bValid = bKnownSpells;
	Split.PlayerIid = Character.PlayerIid;
	Split.Generation = Character.Generation;
	for (FAcCharacterStatState& Stat : Character.Primaries)
	{
		const std::optional<uint32> Value = Effective.GetAttribute(Stat.Id);
		if (!Value)
		{
			return false;
		}
		Stat.BaseValue = Effective.GetAttribute(Stat.Id, true).value();
		Stat.CurrentValue = Stat.EffectiveValue = *Value;
		Stat.InvestedXp = Wire.Attributes.Attributes[Stat.Id - 1].PointsSpent;
		AcAddCharacterSplit(Stat.Id, *Value, Neutral.GetAttribute(Stat.Id).value(),
			Helpful.GetAttribute(Stat.Id).value(), Harmful.GetAttribute(Stat.Id).value(), Split.Primaries);
	}
	for (FAcCharacterStatState& Stat : Character.Vitals)
	{
		const std::optional<uint32> Maximum = Effective.GetVital(Stat.Id);
		const std::optional<uint32> Current = Effective.GetVital(Stat.Id + 1);
		if (!Maximum || !Current)
		{
			return false;
		}
		Stat.BaseValue = Effective.GetVital(Stat.Id, true).value();
		Stat.EffectiveValue = *Maximum;
		Stat.CurrentValue = *Current;
		Stat.InvestedXp = Wire.Attributes.Vitals[(Stat.Id - 1) / 2].Attribute.PointsSpent;
		AcAddCharacterSplit(Stat.Id, *Maximum, Neutral.GetVital(Stat.Id).value(),
			Helpful.GetVital(Stat.Id).value(), Harmful.GetVital(Stat.Id).value(), Split.Vitals);
	}
	for (FAcCharacterSkillState& Skill : Character.Skills)
	{
		if ((Skill.Flags & AC_CHARACTER_RECORD_UNAVAILABLE) != 0)
		{
			continue;
		}
		const std::optional<uint32> Value = Effective.GetSkill(Skill.Id);
		const std::optional<uint32> Base = NeutralSkill.GetSkill(Skill.Id);
		if (!Value || !Base)
		{
			return false;
		}
		const auto Entry = Wire.Skills.Entries.find(Skill.Id);
		Skill.AdvancementClass = AC_CHARACTER_CLASS_UNTRAINED;
		Skill.InvestedXp = 0;
		if (Entry != Wire.Skills.Entries.end())
		{
			const AcCore::FPlayerDescriptionSkill& Record = Entry->second;
			if (Record.AdvancementClass >= AC_CHARACTER_CLASS_UNTRAINED &&
				Record.AdvancementClass <= AC_CHARACTER_CLASS_SPECIALIZED)
			{
				Skill.AdvancementClass = Record.AdvancementClass;
			}
			Skill.InvestedXp = Record.WireExperienceSpent;
			if (!Record.WireVersion)
			{
				Skill.InvestedXp = FMath::Min<uint64>(Skill.InvestedXp + Record.WireInitialLevel, MAX_uint32);
			}
		}
		Skill.BaseValue = *Base;
		Skill.EffectiveValue = *Value;
		Skill.Level = Effective.GetSkillLevel(Skill.Id);
		Skill.bLevelKnown = true;
		AcAddCharacterSplit(Skill.Id, *Value, *Base, HelpfulSkill.GetSkill(Skill.Id).value(),
			HarmfulSkill.GetSkill(Skill.Id).value(), Split.Skills);
	}

	OutCharacter = MoveTemp(Character);
	OutSplit = MoveTemp(Split);
	return true;
}

bool AcProjectCoreCharacter(const AcCore::FShadowState& State, const FAcCoreCharacterTables& Tables,
	const FAcCharacterSnapshotState& Retail, FAcCharacterSnapshotState& OutCharacter,
	FAcCharacterBuffSplitState& OutSplit)
{
	return State.GetQualities() && Retail.bValid && Retail.bComplete && State.GetPlayerId() == Retail.PlayerIid &&
		AcProjectCharacterQualities(*State.GetQualities(), State.GetEnchantmentRegistry(), Tables, Retail,
			OutCharacter, OutSplit);
}

template <typename RecordType>
static void FillNativeRaiseQuote(const AcCore::FPlayerDescriptionQualities& Qualities,
	const AcCore::FQualityTables& Tables, AcCore::ECharacterAdvanceAction Action, uint64 AvailableXp, RecordType& Record)
{
	const std::optional<AcCore::FCharacterAdvanceQuote> One = AcCore::QuoteCharacterAdvance(Qualities, Tables, Action,
		Record.Id, 1);
	const std::optional<AcCore::FCharacterAdvanceQuote> Ten = AcCore::QuoteCharacterAdvance(Qualities, Tables, Action,
		Record.Id, 10);
	if (One && One->bCapped)
	{
		Record.Flags |= AC_CHARACTER_RECORD_CAPPED;
		return;
	}
	Record.CostToRaise1 = One ? One->Cost : 0;
	Record.CostToRaise10 = Ten ? Ten->Cost : 0;
	if (Record.CostToRaise1 && AvailableXp >= Record.CostToRaise1)
	{
		Record.Flags |= AC_CHARACTER_RECORD_CAN_RAISE_1;
	}
	if (Record.CostToRaise10 && AvailableXp >= Record.CostToRaise10)
	{
		Record.Flags |= AC_CHARACTER_RECORD_CAN_RAISE_10;
	}
}

static void FillNativeAdvanceQuotes(const AcCore::FPlayerDescriptionQualities& Qualities,
	const AcCore::FQualityTables& Tables, FAcCharacterSnapshotState& Character)
{
	using AcCore::ECharacterAdvanceAction;
	for (FAcCharacterStatState& Stat : Character.Primaries)
	{
		FillNativeRaiseQuote(Qualities, Tables, ECharacterAdvanceAction::RaiseAttribute, Character.AvailableXp, Stat);
	}
	for (FAcCharacterStatState& Stat : Character.Vitals)
	{
		FillNativeRaiseQuote(Qualities, Tables, ECharacterAdvanceAction::RaiseVital, Character.AvailableXp, Stat);
	}
	for (FAcCharacterSkillState& Skill : Character.Skills)
	{
		if (Skill.AdvancementClass == AC_CHARACTER_CLASS_UNTRAINED)
		{
			const std::optional<AcCore::FCharacterAdvanceQuote> Train =
				AcCore::QuoteCharacterAdvance(Qualities, Tables, ECharacterAdvanceAction::TrainSkill, Skill.Id, 0);
			Skill.TrainCreditCost = Train ? Train->Cost : MAX_uint32;
			if (Train && Character.AvailableSkillCredits >= Train->Cost)
			{
				Skill.Flags |= AC_CHARACTER_RECORD_TRAINABLE;
			}
		}
		else if (Skill.AdvancementClass >= AC_CHARACTER_CLASS_TRAINED)
		{
			FillNativeRaiseQuote(Qualities, Tables, ECharacterAdvanceAction::RaiseSkill, Character.AvailableXp, Skill);
		}
	}
}

static FAcCharacterVitae AcProjectNativeVitae(const FAcNativeCharacterData& Source)
{
	const float Multiplier = Source.Enchantments.GetVitaeValue();
	if (!(Multiplier > 0.0f && Multiplier < 1.0f))
	{
		return {};
	}
	constexpr uint32 RecoveryPoolProperty = 0x81;
	constexpr uint32 RecoveryLevelProperty = 0x8B;
	constexpr uint32 CharacterLevelProperty = 0x19;
	const auto& Integers = Source.Qualities.Properties.Integers.Entries;
	const auto RecoveryLevel = Integers.find(RecoveryLevelProperty);
	const int32 Level = RecoveryLevel != Integers.end() ? RecoveryLevel->second :
		AcReadCharacterInteger(Integers, CharacterLevelProperty);
	const int32 Pool = AcReadCharacterInteger(Integers, RecoveryPoolProperty);
	// The stock curve and rounding are measured in re/wire/vitae-recovery.md.
	const double RoundedThreshold = (2.5 * std::pow(static_cast<double>(FMath::Max(Level, 0)), 2.5) + 20.0) *
		std::pow(static_cast<double>(Multiplier), 5.0) + 0.5;
	const uint32 Threshold = static_cast<uint32>(FMath::Min(RoundedThreshold, static_cast<double>(MAX_uint32)));
	return FAcCharacterVitae::FromBridge(true, Multiplier, static_cast<uint32>(FMath::Max(Pool, 0)), Threshold);
}

bool AcProjectNativeCharacter(const FAcNativeCharacterData& Source, const FAcCoreCharacterTables& Tables,
	uint32 SessionEpoch, uint32 Revision, FAcCharacterSnapshotState& OutCharacter, FAcCharacterBuffSplitState& OutSplit)
{
	FAcCharacterSnapshotState Seed;
	Seed.bValid = Seed.bComplete = true;
	Seed.Flags = AC_CHARACTER_SNAPSHOT_VALID | AC_CHARACTER_SNAPSHOT_COMPLETE;
	Seed.PlayerIid = Source.PlayerId;
	Seed.BridgeEpoch = Seed.PlayerEpoch = SessionEpoch;
	Seed.Generation = Revision;
	for (uint32 Id = 1; Id <= AC_CHARACTER_PRIMARY_COUNT; ++Id)
	{
		Seed.Primaries.Add({Id, AC_CHARACTER_STAT_PRIMARY, AC_CHARACTER_RECORD_VALID});
	}
	for (uint32 Index = 0; Index < AC_CHARACTER_VITAL_COUNT; ++Index)
	{
		Seed.Vitals.Add({1 + 2 * Index, AC_CHARACTER_STAT_VITAL, AC_CHARACTER_RECORD_VALID});
	}
	// The supported client publishes skill slots 1..54, including unavailable slots in the DAT.
	constexpr uint32 RetailSkillCount = 54;
	for (uint32 Id = 1; Id <= RetailSkillCount; ++Id)
	{
		FAcCharacterSkillState& Skill = Seed.Skills.AddDefaulted_GetRef();
		Skill.Id = Id;
		Skill.DisplayOrder = Id - 1;
		Skill.Flags = AC_CHARACTER_RECORD_VALID;
		if (Tables.Qualities.Skills.find(Id) == Tables.Qualities.Skills.end())
		{
			Skill.Flags |= AC_CHARACTER_RECORD_UNAVAILABLE;
		}
	}
	const auto& Properties = AcCharacterCatalog::AugmentationProperties;
	for (uint32 Index = 0; Index < UE_ARRAY_COUNT(Properties); ++Index)
	{
		const int32 Rank = AcReadCharacterInteger(Source.Qualities.Properties.Integers.Entries, Properties[Index]);
		if (Rank > 0)
		{
			Seed.Augmentations.Add({AcCharacterCatalog::AugmentationCatalogId(Index), static_cast<uint32>(Rank),
				AC_CHARACTER_AUGMENTATION_PRESENT | AC_CHARACTER_AUGMENTATION_VALID});
		}
	}
	if (!AcProjectCharacterQualities(Source.Qualities, Source.Enchantments, Tables, MoveTemp(Seed),
		OutCharacter, OutSplit))
	{
		return false;
	}
	OutCharacter.Vitae = AcProjectNativeVitae(Source);
	FillNativeAdvanceQuotes(Source.Qualities, Tables.Qualities, OutCharacter);
	return true;
}
