#pragma once

#include "AcBridgeReaderTypes.h"
#include "AcPreWorldCreationField.h"
#include "Misc/Optional.h"

/**
 * The character creator's step policy (ADR 0046 P3-29): what one arrow of a creation choice asks the
 * client for. Pure over the catalog and the client's echo, so the screen can also ask which arrows
 * have anywhere to go. The client stays the authority (ADR 0020): the screen sends the proposal and
 * shows whatever the client echoes back.
 *
 * Choices (heritage, gender, profession, starting town, each appearance choice) cycle through the
 * catalog's options in their scope, wrapping at either end; a headgear style may also be none, which
 * clears the headgear colour, and a headgear colour needs a headgear. An attribute steps by Direction
 * points (one per click, ten with Shift, as retail spends them) within 10..100; a skill steps within its
 * floor (SkillFloor) and specialized; a shade steps by 0.05 within 0..1.
 */
namespace AcPreWorldCreationStep
{
	/**
	 * The lowest level a trained skill may take for a heritage (#2155): trained (2) when training it is free
	 * (its trained cost, Value0, is 0: the heritage's own entry first, as Arcane Lore's {0, 2}, else the
	 * skill's base option, as Run's), else untrained (1). Retail's skills page locks such a skill at trained
	 * (gmCGSkillsPage_DoSkillRecords: a zero trained cost cannot be untrained). The floor never raises a
	 * skill: one below it stays where it is. The bridge refuses the same proposals
	 * (AcPreWorldCreationSkillFloor).
	 */
	uint32 SkillFloor(const FAcPreWorldCreationCatalogState& Catalog, uint32 HeritageKey, uint32 SkillId);

	/**
	 * The proposal one step of Field (Index: the attribute or skill) in Direction makes from Echo, or unset
	 * when the step changes nothing (a bound, a one-option list, an unknown field). Only an attribute uses
	 * Direction's size (its points); every other field takes its sign.
	 */
	TOptional<AcPreWorldCreationProposal> Step(const FAcPreWorldCreationCatalogState& Catalog,
		const AcPreWorldCreationProposal& Echo, EAcPreWorldCreationField Field, int32 Index, int32 Direction);

	/**
	 * A choice field's values in its scope, in the catalog's order: what Step cycles through, and what an
	 * "N of M" label counts. A headgear style's list starts with none (-1). Empty for a field that is not a
	 * choice.
	 */
	TArray<int32> ChoiceValues(const FAcPreWorldCreationCatalogState& Catalog,
		const AcPreWorldCreationProposal& Proposal, EAcPreWorldCreationField Field);

	/** True for the appearance choices (eyes through footwear colour), the fields a swatch or spinner picks. */
	bool IsAppearanceChoice(EAcPreWorldCreationField Field);

	/** True for the six shade fields. */
	bool IsShade(EAcPreWorldCreationField Field);

	/**
	 * The proposal picking Value for a catalog choice makes from Echo (a radio or swatch click), or unset
	 * when it changes nothing or cannot be made: a field that is not a choice, a value the
	 * catalog does not offer in the field's scope now, or a headgear colour with no headgear.
	 */
	TOptional<AcPreWorldCreationProposal> Choose(const FAcPreWorldCreationCatalogState& Catalog,
		const AcPreWorldCreationProposal& Echo, EAcPreWorldCreationField Field, int32 Value);

	/** The proposal setting a shade field to Shade (clamped to 0..1) makes from Echo, or unset when it changes nothing. */
	TOptional<AcPreWorldCreationProposal> ChooseShade(
		const AcPreWorldCreationProposal& Echo, EAcPreWorldCreationField Field, float Shade);
}
