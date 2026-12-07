#pragma once

#include "InputCoreTypes.h"

/**
 * A/B review keys (development builds only): F1 flips Restored Characters, Shift+F1 retail haze
 * cards, Pause retail glow cards, Shift+Pause retail's room lighting (F6 is retail's components key, #5942).
 * A review key polls the key state directly, once a frame, from the domain that owns what it flips,
 * rather than registering a debug exec binding, so it can stand down for a key the player bound.
 */
namespace AcReviewHotkey
{
	/** Key went down this frame with Shift held as bShifted asks, and the player has not bound it to
	 *  anything (a spell-bar slot, say): a bound key keeps its action and the review key stands down.
	 *  Always false in Shipping. */
	bool WasPressed(class UWorld* World, const FKey& Key, bool bShifted = false);
}
