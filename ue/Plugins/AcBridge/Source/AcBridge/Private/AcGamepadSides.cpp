#include "AcGamepadSides.h"

/** A quick walk along the spell bar passes each spell in less. */
static constexpr float SettleSeconds = 0.2f;

TOptional<FAcGamepadSides::ESide> FAcGamepadSides::Follow(ESide Side, float DeltaSeconds, bool bAtOnce, bool bStarts)
{
	if (Side == ESide::None)
	{
		Reset();
		return {};
	}
	if (Side == ESide::Either || Side == Last)
	{
		Next = ESide::None;
		return {};
	}
	NextSeconds = Next == Side ? NextSeconds + DeltaSeconds : 0.0f;
	Next = Side;
	if (!bAtOnce && NextSeconds < SettleSeconds)
	{
		return {};
	}
	const bool bTurns = Last != ESide::None || bStarts;
	Last = Side;
	Next = ESide::None;
	return bTurns ? TOptional<ESide>(Side) : TOptional<ESide>();
}
