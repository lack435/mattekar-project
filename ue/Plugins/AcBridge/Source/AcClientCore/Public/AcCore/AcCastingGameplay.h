#pragma once

#include "AcCore/AcCoreApi.h"
#include "AcCore/AcSpellRules.h"

#include <filesystem>

namespace AcCore
{
	class FShadowState;

	AC_CORE_API bool LoadPlayerSpellDat(const std::filesystem::path& DatDirectory, FSpellDat& OutDat);
	AC_CORE_API std::optional<FSpellTargetFacts> FindSpellTarget(const FShadowState& World, uint32_t Selection);

	// Spellbook and quickslot entry points require a learned spell before applying the by-ID rules.
	AC_CORE_API FSpellCastDecision PlanKnownSpellCast(const FSpellDat& Dat, const FShadowState& World,
		uint32_t SpellId, uint32_t Selection, std::string_view AccountName);
}
