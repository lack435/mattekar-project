#pragma once

#include "Containers/Array.h"

struct FAcMagicEffectValue;

/**
 * ADR 0046 P4-6 (#2220): the order the player's active effects are listed in, and what the HUD's
 * effects indicator counts. Stateless: both read the model's effects as they are.
 */
namespace AcMagicEffectOrder
{
	/**
	 * The effects' indices in display order: Beneficial, then Harmful, then Unclassified; inside a group
	 * the timed effects soonest-ending first, then those of unknown lifetime, then the ones an item
	 * sustains; ties by name, then by RawEnchantmentId. Every index appears once.
	 */
	void Sort(const TArray<FAcMagicEffectValue>& Effects, TArray<int32>& OutOrder);

	/** The beneficial and harmful counts, and each group's soonest-ending timed effect. */
	struct FCounts
	{
		int32 Beneficial = 0;
		int32 Harmful = 0;
		/** Indices into the effects, INDEX_NONE when the group has no timed effect. */
		int32 SoonestBeneficial = INDEX_NONE;
		int32 SoonestHarmful = INDEX_NONE;
	};

	/** Count the effects; an unclassified effect counts in neither group. */
	FCounts Count(const TArray<FAcMagicEffectValue>& Effects);
}
