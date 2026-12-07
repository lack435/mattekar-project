#include "AcCore/AcCharacterAdvancement.h"
#include "AcCore/AcDerivedQualities.h"
#include "AcCore/AcGameEnvelopes.h"

#include <algorithm>
#include <cstring>
#include <limits>

namespace AcCore
{
	static constexpr uint32_t Untrained = 1;
	static constexpr uint32_t Trained = 2;
	static constexpr uint32_t Specialized = 3;

	static const std::vector<uint32_t>& SkillCurve(const FQualityTables& Tables, uint32_t Class)
	{
		return Class == Specialized ? Tables.SpecializedExperience : Tables.TrainedExperience;
	}

	std::optional<FCharacterAdvanceProgress> ReadCharacterAdvanceProgress(const FPlayerDescriptionQualities& Qualities,
		const FQualityTables& Tables, ECharacterAdvanceAction Action, uint32_t Id)
	{
		const FPlayerDescriptionAttributes& Attributes = Qualities.Attributes;
		switch (Action)
		{
		case ECharacterAdvanceAction::RaiseAttribute:
			if (Id && Id <= Attributes.Attributes.size() && (Attributes.WireMask & (1u << (Id - 1))))
			{
				const FPlayerDescriptionAttribute& Attribute = Attributes.Attributes[Id - 1];
				return FCharacterAdvanceProgress{Attribute.Ranks, Attribute.PointsSpent};
			}
			return {};
		case ECharacterAdvanceAction::RaiseVital:
			if (Id && Id <= Attributes.Vitals.size() * 2 && (Id & 1u) &&
				(Attributes.WireMask & (1u << (Attributes.Attributes.size() + (Id - 1) / 2))))
			{
				const FPlayerDescriptionAttribute& Vital = Attributes.Vitals[(Id - 1) / 2].Attribute;
				return FCharacterAdvanceProgress{Vital.Ranks, Vital.PointsSpent};
			}
			return {};
		case ECharacterAdvanceAction::RaiseSkill:
		case ECharacterAdvanceAction::TrainSkill:
			break;
		default:
			return {};
		}
		if (Tables.Skills.find(Id) == Tables.Skills.end())
		{
			return {};
		}
		const auto Found = Qualities.Skills.Entries.find(Id);
		if (Found == Qualities.Skills.Entries.end())
		{
			return FCharacterAdvanceProgress{0, 0, Untrained};
		}
		const FPlayerDescriptionSkill& Skill = Found->second;
		const uint32_t Class = Skill.AdvancementClass;
		if (Class < Untrained || Class > Specialized)
		{
			return {};
		}
		uint32_t InvestedXp = Skill.WireExperienceSpent;
		uint32_t Ranks = Skill.WireRanks;
		if (!Skill.WireVersion && Class != Untrained)
		{
			InvestedXp += std::min(Skill.WireInitialLevel, std::numeric_limits<uint32_t>::max() - InvestedXp);
			const std::vector<uint32_t>& Curve = SkillCurve(Tables, Class);
			const auto Above = std::upper_bound(Curve.begin(), Curve.end(), InvestedXp);
			Ranks = Above == Curve.begin() ? 0 : static_cast<uint32_t>(Above - Curve.begin() - 1);
		}
		return FCharacterAdvanceProgress{Ranks, InvestedXp, Class};
	}

	std::optional<FCharacterAdvanceQuote> QuoteCharacterAdvance(const FPlayerDescriptionQualities& Qualities,
		const FQualityTables& Tables, ECharacterAdvanceAction Action, uint32_t Id, uint32_t RankGain)
	{
		const std::optional<FCharacterAdvanceProgress> Before = ReadCharacterAdvanceProgress(Qualities, Tables, Action, Id);
		if (!Before)
		{
			return {};
		}
		if (Action == ECharacterAdvanceAction::TrainSkill)
		{
			const int32_t Cost = Tables.Skills.at(Id).TrainingCreditCost;
			if (Before->AdvancementClass != Untrained || Cost < 0 || RankGain)
			{
				return {};
			}
			return FCharacterAdvanceQuote{*Before, 0, static_cast<uint32_t>(Cost)};
		}
		if ((RankGain != 1 && RankGain != 10) ||
			(Action == ECharacterAdvanceAction::RaiseSkill && Before->AdvancementClass < Trained))
		{
			return {};
		}
		const std::vector<uint32_t>& Curve = Action == ECharacterAdvanceAction::RaiseAttribute ? Tables.AttributeExperience :
			Action == ECharacterAdvanceAction::RaiseVital ? Tables.VitalExperience : SkillCurve(Tables, Before->AdvancementClass);
		if (Curve.empty())
		{
			return {};
		}
		const size_t Maximum = Curve.size() - 1;
		if (Before->Ranks >= Maximum)
		{
			return FCharacterAdvanceQuote{*Before, 0, 0, true};
		}
		const size_t Target = std::min<size_t>(Maximum, static_cast<size_t>(Before->Ranks) + RankGain);
		const uint32_t Total = Curve[Target];
		if (Total <= Before->InvestedXp)
		{
			return {};
		}
		return FCharacterAdvanceQuote{*Before, static_cast<uint32_t>(Target - Before->Ranks),
			Total - Before->InvestedXp};
	}

	std::vector<uint8_t> EncodeCharacterAdvance(uint32_t Sequence, ECharacterAdvanceAction Action,
		uint32_t Id, uint32_t Cost)
	{
		const uint32_t Words[] = {GameActionMessageType, Sequence, static_cast<uint32_t>(Action), Id, Cost};
		std::vector<uint8_t> Message(sizeof(Words));
		std::memcpy(Message.data(), Words, sizeof(Words));
		return Message;
	}
}
