#pragma once

#include "HAL/Platform.h"

/** v148 (#3311): the player's vitae penalty in the figures retail's Vitae panel states. */
struct ACBRIDGE_API FAcCharacterVitae
{
	bool bPresent = false;
	/** 100 - round(multiplier x 100), as retail's gmVitaeUI rounds it. */
	int32 PercentLost = 0;
	/** The experience still to earn before the next 1% returns. */
	int64 XpToNextPercent = 0;
	/** The unrounded multiplier for the selected stat footer's separate vitae delta. */
	float Multiplier = 1.0f;

	/** From the bridge's figures: the multiplier (0.85 for 15% lost), the XP pool and the pool that returns 1%. */
	static FAcCharacterVitae FromBridge(bool bInPresent, float Multiplier, uint32 CpPool, uint32 CpThreshold);

	bool operator==(const FAcCharacterVitae& Other) const
	{
		return bPresent == Other.bPresent && PercentLost == Other.PercentLost &&
			XpToNextPercent == Other.XpToNextPercent && Multiplier == Other.Multiplier;
	}
};
