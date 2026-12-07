#pragma once

#include "HAL/Platform.h"

/** Semantic precipitation family resolved by Weather for downstream presentation owners. */
enum class EAcEnvironmentPrecipitationFamilyV1 : uint8
{
	None,
	Rain,
	Snow,
	Dust,
	Ash,
};
