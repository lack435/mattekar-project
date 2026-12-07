#pragma once

#include "AcCore/AcCharacterGenerationDat.h"

namespace AcCore
{
	bool ApplyCreationClothing(const FDatContainer& Portal, uint32_t SetupId,
		const std::vector<FCreationClothingStyle>& Styles, const FCreationClothing& Clothing, FObjDesc& InOutParts);
}
