#include "AcCore/AcDerivedQualities.h"

#include <algorithm>
#include <cstring>
#include <limits>

namespace AcCore
{
	static constexpr uint32_t BurdenWeight = 5;
	static constexpr uint32_t BurdenAugmentation = 230;
	static constexpr uint32_t MeleeAugmentation = 300;
	static constexpr uint32_t MissileAugmentation = 301;
	static constexpr uint32_t MagicAugmentation = 302;
	static constexpr uint32_t JackOfAllTrades = 326;
	static constexpr uint32_t SpecializedSkillLuminosity = 344;
	static constexpr uint32_t AllSkillBonus = 365;
	static constexpr uint32_t HealthBonus = 379;
	static constexpr uint32_t TrainedSkillAndHealthBonus = 390;
	static constexpr uint32_t Untrained = 1;
	static constexpr uint32_t Trained = 2;
	static constexpr uint32_t Specialized = 3;

	static int32_t AsSigned(uint32_t Bits)
	{
		int32_t Value = 0;
		std::memcpy(&Value, &Bits, sizeof(Value));
		return Value;
	}

	static uint32_t RoundQuality(float Value)
	{
		const double Biased = static_cast<double>(Value) + 0.5;
		constexpr double SignedLimit = 0x1p63;
		if (Biased >= -SignedLimit && Biased < SignedLimit)
		{
			return static_cast<uint32_t>(static_cast<int64_t>(Biased));
		}
		return 0;
	}

	FDerivedQualities::FDerivedQualities(const FPlayerDescriptionQualities& InQualities,
		const FEnchantmentRegistry& InRegistry, const FQualityTables& InTables)
		: Qualities(InQualities), Registry(InRegistry), Tables(InTables)
	{
	}

	int32_t FDerivedQualities::GetInteger(uint32_t Key) const
	{
		const auto& Integers = Qualities.Properties.Integers.Entries;
		const auto Entry = Integers.find(Key);
		return Entry == Integers.end() ? 0 : Entry->second;
	}

	uint32_t FDerivedQualities::GetPositiveInteger(uint32_t Key) const
	{
		return static_cast<uint32_t>(std::max(GetInteger(Key), 0));
	}

	std::optional<uint32_t> FDerivedQualities::GetAttribute(uint32_t Id, bool bRaw) const
	{
		const uint32_t Index = Id - 1u;
		const FPlayerDescriptionAttributes& Cache = Qualities.Attributes;
		if (Index >= Cache.Attributes.size() || !(Cache.WireMask & (1u << Index)))
		{
			return std::nullopt;
		}
		const FPlayerDescriptionAttribute& Attribute = Cache.Attributes[Index];
		const uint32_t Value = Attribute.InitialLevel + Attribute.Ranks;
		if (bRaw || !Registry.IsPresent())
		{
			return Value;
		}
		const float Modified = Registry.ApplyModifiers(EEnchantmentQuality::Attribute, Id, static_cast<float>(Value));
		return RoundQuality(std::max(Modified, Value < 10u ? 1.0f : 10.0f));
	}

	std::optional<uint32_t> FDerivedQualities::Calculate(const FQualityFormula& Formula, bool bRaw) const
	{
		if (!Formula.Divisor)
		{
			return std::nullopt;
		}
		const uint32_t First = GetAttribute(Formula.FirstAttribute, bRaw).value_or(0);
		const uint32_t Second = GetAttribute(Formula.SecondAttribute, bRaw).value_or(0);
		const uint32_t Numerator = Formula.Constant + First * Formula.FirstFactor + Second * Formula.SecondFactor;
		return static_cast<uint32_t>((uint64_t{Numerator} + Formula.Divisor / 2u) / Formula.Divisor);
	}

	std::optional<uint32_t> FDerivedQualities::GetVital(uint32_t Id, bool bRaw) const
	{
		const uint32_t Index = (Id - 1u) / 2u;
		const FPlayerDescriptionAttributes& Cache = Qualities.Attributes;
		if (Index >= Cache.Vitals.size())
		{
			return std::nullopt;
		}
		const bool bHasRecord = (Cache.WireMask & (0x40u << Index)) != 0;
		const FPlayerDescriptionVital& Vital = Cache.Vitals[Index];
		if (!(Id & 1u))
		{
			// The retail secondary-quality filter permits only maximum IDs 1, 3, and 5.
			if (!bHasRecord)
			{
				return std::nullopt;
			}
			// As retail's bounds check: never below zero, nor above the maximum.
			if (Vital.CurrentValue > static_cast<uint32_t>(std::numeric_limits<int32_t>::max()))
			{
				return 0u;
			}
			const std::optional<uint32_t> Maximum = GetVital(Id - 1u);
			return Maximum ? std::min(Vital.CurrentValue, *Maximum) : Vital.CurrentValue;
		}
		const std::optional<uint32_t> Formula = Calculate(Tables.VitalFormulas[Index], bRaw);
		if (!Formula)
		{
			return std::nullopt;
		}

		uint32_t Value = *Formula;
		if (Id == 1)
		{
			Value += static_cast<uint32_t>(GetInteger(HealthBonus)) +
				2u * GetPositiveInteger(TrainedSkillAndHealthBonus);
		}
		if (bHasRecord)
		{
			Value += Vital.Attribute.InitialLevel + Vital.Attribute.Ranks;
		}
		else if (!Value)
		{
			return std::nullopt;
		}
		if (bRaw || !Registry.IsPresent())
		{
			return Value;
		}
		const float Modified = Registry.ApplyModifiers(EEnchantmentQuality::Vital, Id, static_cast<float>(Value));
		return RoundQuality(std::max(Modified, Value < 5u ? 1.0f : 5.0f));
	}

	static uint32_t GetGroupAugmentation(uint32_t Skill)
	{
		switch (Skill)
		{
		case 31: case 32: case 33: case 34: case 43:
			return MagicAugmentation;
		case 41: case 44: case 45: case 46: case 49:
			return MeleeAugmentation;
		case 47:
			return MissileAugmentation;
		default:
			return 0;
		}
	}

	static uint32_t GetSkillRanks(const std::vector<uint32_t>& Thresholds, uint32_t Spent)
	{
		// A server's own curve may not rise throughout; the ranks end at the first threshold not reached.
		const auto Above = std::find_if(Thresholds.begin(), Thresholds.end(),
			[Spent](uint32_t Threshold) { return Threshold > Spent; });
		return Above == Thresholds.begin() ? 0 : static_cast<uint32_t>(Above - Thresholds.begin() - 1);
	}

	// A skill record's trained start and ranks (Skill::_init_level + _level_from_pp). A record whose version word is
	// zero carries its start in experience instead.
	static uint32_t GetRecordLevel(const FPlayerDescriptionSkill& Skill, uint32_t Class, const FQualityTables& Tables)
	{
		uint32_t Level = 0;
		uint32_t Experience = Skill.WireExperienceSpent;
		if (Skill.WireVersion)
		{
			Level += Skill.WireInitialLevel;
		}
		else
		{
			Experience += std::min(Skill.WireInitialLevel, std::numeric_limits<uint32_t>::max() - Experience);
		}
		if (Class == Trained)
		{
			Level += GetSkillRanks(Tables.TrainedExperience, Experience);
		}
		else if (Class == Specialized)
		{
			Level += GetSkillRanks(Tables.SpecializedExperience, Experience);
		}
		return Level;
	}

	uint32_t FDerivedQualities::GetSkillLevel(uint32_t Id) const
	{
		const auto Record = Qualities.Skills.Entries.find(Id);
		if (Record == Qualities.Skills.Entries.end())
		{
			return 0;
		}
		uint32_t Class = Record->second.AdvancementClass;
		if (Class < Untrained || Class > Specialized)
		{
			Class = Untrained;
		}
		return GetRecordLevel(Record->second, Class, Tables);
	}

	uint32_t FDerivedQualities::GetSkillClass(uint32_t Id) const
	{
		const auto Record = Qualities.Skills.Entries.find(Id);
		const uint32_t Class = Record != Qualities.Skills.Entries.end() ? Record->second.AdvancementClass : Untrained;
		return Class < Untrained || Class > Specialized ? Untrained : Class;
	}

	bool FDerivedQualities::IsSkillUsable(uint32_t Id) const
	{
		const auto Definition = Tables.Skills.find(Id);
		return Definition != Tables.Skills.end() &&
			AsSigned(Definition->second.MinimumClass) <= static_cast<int32_t>(GetSkillClass(Id));
	}

	std::optional<uint32_t> FDerivedQualities::GetSkill(uint32_t Id, bool bRaw) const
	{
		const auto Definition = Tables.Skills.find(Id);
		if (Definition == Tables.Skills.end())
		{
			return std::nullopt;
		}

		const auto& Records = Qualities.Skills.Entries;
		const auto Record = Records.find(Id);
		const bool bHasRecord = Record != Records.end();
		const uint32_t Class = GetSkillClass(Id);

		uint32_t Value = 0;
		if (IsSkillUsable(Id))
		{
			const std::optional<uint32_t> Formula = Calculate(Definition->second.Formula, bRaw);
			if (!Formula)
			{
				return std::nullopt;
			}
			Value = *Formula;
		}
		if (bHasRecord)
		{
			Value += GetRecordLevel(Record->second, Class, Tables);
		}

		Value += GetPositiveInteger(AllSkillBonus);
		const uint32_t Group = GetGroupAugmentation(Id);
		if (Group && GetPositiveInteger(Group))
		{
			Value += 10;
		}
		if (Class != Untrained)
		{
			Value += GetPositiveInteger(TrainedSkillAndHealthBonus);
		}
		if (!bRaw)
		{
			if (Registry.IsPresent())
			{
				const float Modified =
					Registry.ApplyModifiers(EEnchantmentQuality::Skill, Id, static_cast<float>(AsSigned(Value)));
				Value = Modified <= 0.5f ? 0u : RoundQuality(Modified);
			}
			if (GetPositiveInteger(JackOfAllTrades))
			{
				Value += 5;
			}
			if (Class == Specialized)
			{
				Value += 2u * GetPositiveInteger(SpecializedSkillLuminosity);
			}
		}
		return Value;
	}

	FBurden FDerivedQualities::GetBurden() const
	{
		FBurden Result{};
		Result.Weight = GetInteger(BurdenWeight);
		const int32_t Strength = AsSigned(GetAttribute(1).value_or(10));
		if (Strength > 0)
		{
			const int32_t Scaled = AsSigned(static_cast<uint32_t>(GetInteger(BurdenAugmentation)) * 30u);
			const uint32_t Units = 150u + static_cast<uint32_t>(std::clamp(Scaled, 0, 150));
			Result.Capacity = AsSigned(static_cast<uint32_t>(Strength) * Units);
		}
		Result.Load = Result.Capacity <= 0 ? 3.0f :
			static_cast<float>(static_cast<double>(std::max(0, Result.Weight)) / Result.Capacity);
		Result.MovementMultiplier = std::clamp(2.0f - Result.Load, 0.0f, 1.0f);
		Result.bCanJump = Result.Load < 2.0f;
		return Result;
	}
}
