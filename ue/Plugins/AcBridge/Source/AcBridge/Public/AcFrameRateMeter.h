#pragma once

#include "Math/UnrealMathUtility.h"
#include "Misc/Optional.h"

/** One reading of the frame-rate meter, in frames per second. */
struct FAcFrameRateReading
{
	double Rendered = 0.0;
	/** What reached the display, generated frames included. */
	double Presented = 0.0;

	/** Whether a frame generator really added frames: more than a stray extra one in the interval. */
	bool HasGeneratedFrames() const { return Presented > Rendered * 1.25; }
};

/** The HUD's time-weighted presentation rate, refreshed four times per second. */
class FAcFrameRateMeter final
{
public:
	void Toggle()
	{
		bEnabled = !bEnabled;
		Seconds = 0.0;
		Frames = 0;
		PresentedFrames = 0;
	}
	bool IsEnabled() const { return bEnabled; }
	void Reset() { *this = FAcFrameRateMeter(); }
	/** Presented is how many frames the generator says reached the display since the last sample, this
	 *  rendered one included. It varies from frame to frame, so it is summed over the interval. */
	TOptional<FAcFrameRateReading> Sample(float DeltaSeconds, int32 Presented = 1)
	{
		if (!bEnabled || !FMath::IsFinite(DeltaSeconds) || DeltaSeconds <= 0.0f)
		{
			return {};
		}
		Seconds += DeltaSeconds;
		++Frames;
		PresentedFrames += FMath::Max(Presented, 0);
		if (Seconds < 0.25)
		{
			return {};
		}
		const FAcFrameRateReading Reading{Frames / Seconds, PresentedFrames / Seconds};
		Seconds = 0.0;
		Frames = 0;
		PresentedFrames = 0;
		return Reading;
	}

private:
	bool bEnabled = false;
	double Seconds = 0.0;
	uint32 Frames = 0;
	uint32 PresentedFrames = 0;
};
