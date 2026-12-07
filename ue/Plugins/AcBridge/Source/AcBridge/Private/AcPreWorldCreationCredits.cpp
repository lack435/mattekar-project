#include "AcPreWorldCreationCredits.h"

namespace AcPreWorldCreationCredits
{
	FSkillCosts SkillCosts(const FAcPreWorldCreationCatalogState& Catalog, uint32 HeritageKey, uint32 SkillId)
	{
		const FAcPreWorldCreationOptionState* Base = nullptr;
		for (const FAcPreWorldCreationOptionState& Option : Catalog.Options)
		{
			if (Option.Kind != AC_PREWORLD_CREATION_OPTION_SKILL || Option.NativeIndex != SkillId)
			{
				continue;
			}
			const bool bHeritageEntry = (Option.Flags & AC_PREWORLD_CREATION_OPTION_FLAG_HERITAGE_DEFAULT) != 0u;
			if (bHeritageEntry && Option.HeritageKey == HeritageKey)
			{
				return FSkillCosts{Option.Value0, Option.Value1};
			}
			if (!bHeritageEntry && Option.HeritageKey == 0u && Option.GenderKey == 0u && !Base)
			{
				Base = &Option;
			}
		}
		return Base ? FSkillCosts{Base->Value0, Base->Value1} : FSkillCosts{};
	}

	int32 SkillLevelCost(const FSkillCosts& Costs, uint32 Level)
	{
		return Level >= 3u ? Costs.SpecTotal : Level == 2u ? Costs.Train : 0;
	}

	int32 SkillStepCost(const FSkillCosts& Costs, uint32 FromLevel, uint32 ToLevel)
	{
		return SkillLevelCost(Costs, ToLevel) - SkillLevelCost(Costs, FromLevel);
	}

	int32 PredictedRemainingSkillCredits(const FAcPreWorldCreationCatalogState& Catalog,
		const FAcPreWorldCreationStateState& State, const AcPreWorldCreationProposal& Draft)
	{
		const AcPreWorldCreationProposal& Echo = State.Echo;
		int64 Remaining = static_cast<int64>(State.RemainingSkillCredits);
		const uint32 Count = FMath::Min<uint32>(
			FMath::Max(Echo.skill_count, Draft.skill_count), AC_PREWORLD_CREATION_MAX_SKILLS);
		for (uint32 Skill = 0u; Skill < Count; ++Skill)
		{
			if (Draft.skill_levels[Skill] != Echo.skill_levels[Skill])
			{
				Remaining -= SkillStepCost(SkillCosts(Catalog, Echo.heritage_key, Skill), Echo.skill_levels[Skill],
					Draft.skill_levels[Skill]);
			}
		}
		return static_cast<int32>(FMath::Clamp<int64>(Remaining, MIN_int32, MAX_int32));
	}

	int32 PredictedRemainingAttributeCredits(
		const FAcPreWorldCreationStateState& State, const AcPreWorldCreationProposal& Draft)
	{
		int64 Remaining = static_cast<int64>(State.RemainingAttributeCredits);
		for (int32 Attribute = 0; Attribute < 6; ++Attribute)
		{
			Remaining -= static_cast<int64>(Draft.attributes[Attribute]) -
				static_cast<int64>(State.Echo.attributes[Attribute]);
		}
		return static_cast<int32>(FMath::Clamp<int64>(Remaining, MIN_int32, MAX_int32));
	}

	bool IsAffordable(const FAcPreWorldCreationCatalogState& Catalog, const FAcPreWorldCreationStateState& State,
		const AcPreWorldCreationProposal& Current, const AcPreWorldCreationProposal& Next)
	{
		const uint32 Count = FMath::Min<uint32>(Next.skill_count, AC_PREWORLD_CREATION_MAX_SKILLS);
		for (uint32 Skill = 0u; Skill < Count; ++Skill)
		{
			if (Next.skill_levels[Skill] != Current.skill_levels[Skill] &&
				SkillStepCost(SkillCosts(Catalog, State.Echo.heritage_key, Skill), Current.skill_levels[Skill],
					Next.skill_levels[Skill]) >= UnavailableStepCost)
			{
				return false;
			}
		}
		const int32 SkillsNow = PredictedRemainingSkillCredits(Catalog, State, Current);
		const int32 SkillsNext = PredictedRemainingSkillCredits(Catalog, State, Next);
		const int32 AttributesNow = PredictedRemainingAttributeCredits(State, Current);
		const int32 AttributesNext = PredictedRemainingAttributeCredits(State, Next);
		return !(SkillsNext < SkillsNow && SkillsNext < 0) && !(AttributesNext < AttributesNow && AttributesNext < 0);
	}

	bool DragAttribute(AcPreWorldCreationProposal& InOutDraft, int32 Total, int32 Index, int32 Wanted, uint8 Locked,
		int32& InOutNext)
	{
		constexpr int32 Count = 6;
		constexpr int32 Minimum = 10;
		if (Index < 0 || Index >= Count)
		{
			return false;
		}
		const auto IsHeld = [&](int32 Attribute)
		{
			return Attribute == Index || (Locked & (1u << Attribute)) != 0u;
		};
		int64 Held = 0;
		int64 Sum = 0;
		for (int32 Attribute = 0; Attribute < Count; ++Attribute)
		{
			const int64 Value = InOutDraft.attributes[Attribute];
			Held += IsHeld(Attribute) ? Value : Minimum;
			Sum += Value;
		}
		const int64 Current = InOutDraft.attributes[Index];
		int64 Target = FMath::Max<int64>(Wanted, Minimum);
		if (Target > Current)
		{
			Target = FMath::Min<int64>(Target, Current + FMath::Max<int64>(Total - Held, 0));
		}
		if (Target == Current)
		{
			return false;
		}
		InOutDraft.attributes[Index] = static_cast<uint32>(Target);
		int64 Excess = Sum - Current + Target - Total;
		int32 Next = (InOutNext % Count + Count) % Count;
		for (int32 Idle = 0; Excess > 0 && Idle < Count;)
		{
			const int32 Attribute = Next;
			Next = (Next + 1) % Count;
			if (IsHeld(Attribute) || InOutDraft.attributes[Attribute] <= static_cast<uint32>(Minimum))
			{
				++Idle;
				continue;
			}
			--InOutDraft.attributes[Attribute];
			--Excess;
			Idle = 0;
		}
		InOutNext = Next;
		return true;
	}
}
