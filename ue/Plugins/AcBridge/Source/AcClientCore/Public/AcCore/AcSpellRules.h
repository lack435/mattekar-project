#pragma once

#include "AcCore/AcCoreApi.h"
#include "AcCore/AcSpellDat.h"

#include <array>
#include <cstdint>
#include <optional>
#include <set>
#include <string_view>

namespace AcCore
{
	enum class ESpellCastOutcome
	{
		UnknownSpell,
		InvalidFormula,
		MissingComponents,
		SelectTarget,
		CannotTargetSelf,
		TargetUnavailable,
		CannotTargetStack,
		IncompatibleTarget,
		CasterUnavailable,
		SendUntargeted,
		SendTargeted,
	};

	struct FSpellTargetFacts
	{
		uint32_t ItemType = 0;
		bool bStacked = false;
		bool bPlayerOrAttackable = false;
		bool bPet = false;
	};

	struct FSpellCastContext
	{
		uint32_t PlayerId = 0;
		bool bPlayerObjectPresent = false;
		bool bComponentsRequired = true;
		std::string_view AccountName;
		// Current augmentation counts indexed by school (1 through 5).
		std::array<int32_t, 5> SchoolAugmentations{};
		// The caller supplies the classes present in the player's component tracker
		// and the separate inventory set used for magic pack ownership.
		std::set<uint32_t> OwnedComponentClasses;
		std::set<uint32_t> OwnedMagicPackClasses;
		uint32_t SelectedId = 0;
		std::optional<FSpellTargetFacts> SelectedTarget;
	};

	struct FSpellCastDecision
	{
		ESpellCastOutcome Outcome = ESpellCastOutcome::UnknownSpell;
		uint32_t TargetId = 0;
		bool bShowCastingNotice = false;
	};

	struct FDisplayedSpellMana
	{
		int32_t Base = 0;
		int32_t PerTarget = 0;
	};

	// Known spell selection belongs to the caller. This is the normal by-ID cast path.
	FSpellCastDecision EvaluateSpellCast(const FSpellDat& Dat, uint32_t SpellId, const FSpellCastContext& Context);
	// For selection-based spells. The caller handles self-targeted and untargeted spells first.
	AC_CORE_API ESpellCastOutcome CheckSpellTarget(uint32_t TargetMask, uint32_t PlayerId,
		uint32_t SelectedId, const FSpellTargetFacts* Target);

	// False, with the output cleared, for a malformed version 2 divisor.
	AC_CORE_API bool ResolveSpellFormula(const FSpellBase& Spell, std::string_view AccountName,
		bool bScarabOnly, FSpellFormula& OutFormula);
	AC_CORE_API bool ResolveSpellFormulaFromSeed(const FSpellBase& Spell, uint32_t Seed,
		bool bScarabOnly, FSpellFormula& OutFormula);
	// GetAppropriateSpellFormula's choice of the scarab-only formula: the player has an augmentation in the spell's
	// school (SchoolAugmentations by school, 1 to 5) or holds that school's magic pack (a focus).
	AC_CORE_API bool UsesScarabOnlyFormula(const FSpellBase& Spell, const std::array<int32_t, 5>& SchoolAugmentations,
		bool bHoldsSchoolPack);
	uint32_t GetSpellTargetMask(const FSpellFormula& Formula);
	// Retail's spell icon backdrop is keyed by this formula tier (up to 10).
	AC_CORE_API uint32_t GetSpellScarabLevel(const FSpellBase& Spell);

	AC_CORE_API FDisplayedSpellMana GetDisplayedSpellMana(const FSpellBase& Spell);
	// Current skills in school order (war, life, item, creature, void).
	AC_CORE_API float GetDisplayedSpellRange(const FSpellBase& Spell, const std::array<int32_t, 5>& SchoolSkills);
}
