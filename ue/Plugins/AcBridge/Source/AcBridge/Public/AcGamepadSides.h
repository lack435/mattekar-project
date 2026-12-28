#pragma once

#include "HAL/Platform.h"
#include "Misc/Optional.h"

/**
 * #10029: which side the gamepad's next action is for, a friend's (a helpful spell, a kit waiting for its target) or an
 * enemy's (an attack spell, a weapon). When it changes, the last target of the new side is selected again: UAcBridgeInput
 * asks the session for it, which knows who that was.
 */
class ACBRIDGE_API FAcGamepadSides final
{
public:
	enum class ESide : uint8
	{
		/** At peace with nothing waiting: the next side is a start, not a change. */
		None,
		/** For neither, as a spell on the player alone is: the side before it holds on. */
		Either,
		Help,
		Fight
	};

	/** A frame's side: the one to turn to now, when it changed. A selected spell counts once it has stayed selected for a
	 *  moment, so walking along the spell bar does not send the target back and forth; bAtOnce for anything else, and as the
	 *  spell is cast. bStarts: turn to the side from None too, as for an item the player just used. */
	TOptional<ESide> Follow(ESide Side, float DeltaSeconds, bool bAtOnce, bool bStarts);
	void Reset() { *this = {}; }
	bool IsHelping() const { return Last == ESide::Help; }

private:
	ESide Last = ESide::None;
	ESide Next = ESide::None;
	float NextSeconds = 0.0f;
};
