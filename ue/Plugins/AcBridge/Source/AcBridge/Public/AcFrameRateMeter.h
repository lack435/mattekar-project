#pragma once

#include "Math/UnrealMathUtility.h"
#include "Misc/Optional.h"

/** The HUD's time-weighted presentation rate, refreshed four times per second. */
class FAcFrameRateMeter final
{
public:
	void Toggle()
	{
		bEnabled = !bEnabled;
		Seconds = 0.0;
		Frames = 0;
	}
	bool IsEnabled() const { return bEnabled; }
	void Reset() { *this = FAcFrameRateMeter(); }
	TOptional<double> Sample(float DeltaSeconds)
	{
		if (!bEnabled || !FMath::IsFinite(DeltaSeconds) || DeltaSeconds <= 0.0f)
		{
			return {};
		}
		Seconds += DeltaSeconds;
		++Frames;
		if (Seconds < 0.25)
		{
			return {};
		}
		const double Rate = Frames / Seconds;
		Seconds = 0.0;
		Frames = 0;
		return Rate;
	}

private:
	bool bEnabled = false;
	double Seconds = 0.0;
	uint32 Frames = 0;
};
