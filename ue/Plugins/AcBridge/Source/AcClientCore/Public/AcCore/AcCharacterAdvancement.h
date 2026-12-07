#pragma once

#include "AcCore/AcCoreApi.h"

#include <cstdint>
#include <optional>
#include <vector>

namespace AcCore
{
	struct FPlayerDescriptionQualities;
	struct FQualityTables;

	// The GameAction opcodes measured in re/wire/character-advancement.md.
	enum class ECharacterAdvanceAction : uint32_t
	{
		RaiseVital = 0x0044,
		RaiseAttribute = 0x0045,
		RaiseSkill = 0x0046,
		TrainSkill = 0x0047
	};

	struct FCharacterAdvanceProgress
	{
		uint32_t Ranks = 0;
		uint32_t InvestedXp = 0;
		uint32_t AdvancementClass = 0;
	};

	struct FCharacterAdvanceQuote
	{
		FCharacterAdvanceProgress Before;
		uint32_t RankGain = 0;
		uint32_t Cost = 0;
		bool bCapped = false;
	};

	AC_CORE_API std::optional<FCharacterAdvanceProgress> ReadCharacterAdvanceProgress(
		const FPlayerDescriptionQualities& Qualities, const FQualityTables& Tables, ECharacterAdvanceAction Action,
		uint32_t Id);
	AC_CORE_API std::optional<FCharacterAdvanceQuote> QuoteCharacterAdvance(const FPlayerDescriptionQualities& Qualities,
		const FQualityTables& Tables, ECharacterAdvanceAction Action, uint32_t Id, uint32_t RankGain);
	AC_CORE_API std::vector<uint8_t> EncodeCharacterAdvance(uint32_t Sequence, ECharacterAdvanceAction Action,
		uint32_t Id, uint32_t Cost);
}
