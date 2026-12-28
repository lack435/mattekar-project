#pragma once

#include "AcCore/AcCoreApi.h"
#include "AcCore/AcSpellRules.h"

#include <filesystem>
#include <vector>

namespace AcCore
{
	class FShadowState;

	AC_CORE_API bool LoadPlayerSpellDat(const std::filesystem::path& DatDirectory, FSpellDat& OutDat);
	AC_CORE_API std::optional<FSpellTargetFacts> FindSpellTarget(const FShadowState& World, uint32_t Selection);

	// The by-ID rules for any spell in the installed tables: as in retail, the server refuses one the player has not learned.
	AC_CORE_API FSpellCastDecision PlanSpellCast(const FSpellDat& Dat, const FShadowState& World,
		uint32_t SpellId, uint32_t Selection, std::string_view AccountName);

	/** #10024: a helpful item spell (Impenetrability, a bane, Blood Drinker), which the server passes on to what the one it is
	 *  cast on wears or wields. The client casts no helpful creature spell made for others on the caster, so it is not one. */
	AC_CORE_API bool IsHelpfulItemSpell(const FSpellDat& Dat, uint32_t SpellId);
	/** Who a gamepad's cast button gives a helpful item spell: the selection when that is another player who can't be attacked
	 *  (or is a fellow) or an item of the player's own that the spell is for, else the player. 0 for any other spell. */
	AC_CORE_API uint32_t FindHelpfulSpellTarget(const FSpellDat& Dat, const FShadowState& World, uint32_t SpellId,
		uint32_t Selection);
	/** What the player may give one at home: the player, then each thing worn or wielded that it is for, head to hand, then the
	 *  shields carried. The client wields no shield with a caster, so in the magic stance a shield is in a pack. */
	AC_CORE_API std::vector<uint32_t> FindHelpfulSpellChoices(const FSpellDat& Dat, const FShadowState& World, uint32_t SpellId);
}
