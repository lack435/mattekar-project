#include "AcPreWorldCreationSkills.h"

#include "AcCharacterDomain.h"

namespace AcPreWorldCreationSkills
{
	int32 LevelBonus(uint32 Level)
	{
		return Level == 3u ? SpecializedBonus : Level == 2u ? TrainedBonus : 0;
	}

	int32 AttributeIndex(uint32 Selector)
	{
		// Retail's CharGenState_GetAttribute: 3 reads quickness and 4 coordination, the proposal's 3 and 2.
		switch (Selector)
		{
		case 1: return 0;
		case 2: return 1;
		case 3: return 3;
		case 4: return 2;
		case 5: return 4;
		case 6: return 5;
		default: return INDEX_NONE;
		}
	}

	int32 SkillScore(const FAcCharacterCatalogEntry* Definition, const AcPreWorldCreationProposal& Draft, uint32 SkillId)
	{
		if (!Definition || Definition->FormulaDivisor == 0u)
		{
			return 0;
		}
		const uint32 Level = SkillId < FMath::Min<uint32>(Draft.skill_count, AC_PREWORLD_CREATION_MAX_SKILLS)
			? Draft.skill_levels[SkillId] : 0u;
		if (Level < Definition->MinimumLevel)
		{
			return 0;
		}
		const auto Attribute = [&Draft](uint32 Selector) -> int64
		{
			const int32 Index = AttributeIndex(Selector);
			return Index == INDEX_NONE ? 0 : static_cast<int64>(Draft.attributes[Index]);
		};
		// Retail's SkillFormula_Calculate, rounding half up.
		const int64 Numerator = static_cast<int64>(Definition->FormulaX) * Attribute(Definition->Attribute1) +
			static_cast<int64>(Definition->FormulaY) * Attribute(Definition->Attribute2) +
			static_cast<int64>(Definition->FormulaW);
		const double Score = FMath::FloorToDouble(
			static_cast<double>(Numerator) / static_cast<double>(Definition->FormulaDivisor) + 0.5);
		return static_cast<int32>(Score) + LevelBonus(Level);
	}

	ESection SkillSection(uint32 Level, uint32 MinimumLevel)
	{
		switch (Level)
		{
		case 3u: return ESection::Specialized;
		case 2u: return ESection::Trained;
		case 1u: return MinimumLevel < 2u ? ESection::UseableUntrained : ESection::UnuseableUntrained;
		default: return ESection::Hidden;
		}
	}
}
