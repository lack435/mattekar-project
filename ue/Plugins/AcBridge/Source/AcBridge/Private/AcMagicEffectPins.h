#pragma once

#include "AcLayoutProfileStore.h"
#include "AcMagicModel.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"

/**
 * #2190: the HUD's pinned effects (the layout profile's `EffectPins` `pins`), resolved against the player's
 * effects. Stateless: the Magic domain owns the pins, the HUD row and the Magic window read them through here.
 *
 * A pin's key is its spell category (every level of a spell line shares it), or its spell when the category is
 * 0. Of the effects a pin matches, the winner is the highest power level, then the most time left (an untimed
 * effect has the most); ties keep the snapshot's order.
 */
namespace AcMagicEffectPins
{
	/** A pin as the HUD row shows it now. */
	struct FResolvedPin
	{
		/** The pin's own key, as recorded. */
		int64 Category = 0;
		int64 SpellId = 0;
		/** The winning effect's index into the effects, INDEX_NONE while nothing it matches is on the player. */
		int32 EffectIndex = INDEX_NONE;
		/** What the slot shows: the winner's spell, else the catalog's definition of the pinned spell, else the cache. */
		int64 ShownSpellId = 0;
		FString Name;
		FString Description;
		int64 IconId = 0;
		int32 ScarabLevel = 0;
		int32 Bitfield = 0;
		/** The winner's kind and lifetime (Unclassified and Unknown while inactive). */
		EAcMagicEffectClassification Classification = EAcMagicEffectClassification::Unclassified;
		EAcMagicEffectLifetime Lifetime = EAcMagicEffectLifetime::Unknown;
		/** The winner's time left now (a timed effect only). */
		float RemainingSeconds = 0.0f;
		/** How full the slot is: time left over that cast's duration; 1 for an untimed effect; 0 inactive. */
		float Fill = 0.0f;
		/** The pinned spell is in the player's spellbook (an inactive pin's click opens it there). */
		bool bLearned = false;

		bool IsActive() const { return EffectIndex != INDEX_NONE; }
	};

	/** Effect matches Pin's key. */
	bool Matches(const FAcLayoutEffectPin& Pin, const FAcMagicEffectValue& Effect);

	/** The pin Effect would make: its key and a display cache of its name and icon. */
	FAcLayoutEffectPin MakePin(const FAcMagicEffectValue& Effect);

	/** The index of the pin Effect matches, or INDEX_NONE. */
	int32 FindPin(TConstArrayView<FAcLayoutEffectPin> Pins, const FAcMagicEffectValue& Effect);

	/** The index of Effects' winner for Pin, or INDEX_NONE. ElapsedSeconds is the time since the snapshot arrived. */
	int32 FindWinner(const FAcLayoutEffectPin& Pin, TConstArrayView<FAcMagicEffectValue> Effects, float ElapsedSeconds);

	/**
	 * Every pin, in pin order, against the player's Effects and the spell catalog (Spells), ElapsedSeconds after the
	 * snapshot arrived.
	 */
	TArray<FResolvedPin> Resolve(TConstArrayView<FAcLayoutEffectPin> Pins, TConstArrayView<FAcMagicEffectValue> Effects,
		TConstArrayView<FAcMagicSpellValue> Spells, float ElapsedSeconds);
}
