#pragma once

#include "HAL/Platform.h"

namespace AcCore
{
	class FPlayerMovement;
	class FShadowState;
	struct FPlayerMovementSnapshot;
}

/**
 * #6481: the range check one of retail's approach-bound windows keeps on its object (re/wire/approach-bound-windows.md).
 * From the window's opening the object is checked once a second; the first check that finds the player out of range, or
 * the object gone, closes the window, once. A different object (or none) starts over.
 */
class FAcNativeApproachRange final
{
public:
	/** Whether the window showing ObjectId (0: none) closes now for range. */
	bool HasLeft(uint32 ObjectId, double Range, const AcCore::FShadowState& World, AcCore::FPlayerMovement& Player,
		const AcCore::FPlayerMovementSnapshot& Movement, double Now);

private:
	uint32 WatchedId = 0;
	double NextCheck = 0.0;
	bool bLeft = false;
};

/** The object's use radius as its description gives it (0 when it gives none, or the object is unknown). */
double AcNativeUseRadius(const AcCore::FShadowState& World, uint32 ObjectId);
