#pragma once

#include "AcCore/AcBarberAppearance.h"

namespace AcCore
{
	AC_CORE_API bool BuildCharacterCreationPreview(const FDatContainer& Portal,
		const FCharacterGenerationTables& Tables, const FCharacterCreation& Choice,
		uint32_t& OutSetupId, FBarberPreview& OutPreview);
}
