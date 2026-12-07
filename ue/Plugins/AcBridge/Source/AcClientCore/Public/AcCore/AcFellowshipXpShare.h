#pragma once

#include "AcCore/AcCoreApi.h"

#include <cstdint>
#include <vector>

namespace AcCore
{
	struct FFellowshipFullUpdate;

	struct FFellowshipXpShare
	{
		uint32_t Weight = 0;
		uint32_t TotalWeight = 0; // Zero indicates an unavailable weighted share.
	};

	// Returns weights in the copied roster's order, or no rows when the shares are unknown.
	AC_CORE_API std::vector<FFellowshipXpShare> ComputeFellowshipXpShares(
		const FFellowshipFullUpdate& Fellowship, const std::vector<uint64_t>& CharacterLevelExperience);
}
