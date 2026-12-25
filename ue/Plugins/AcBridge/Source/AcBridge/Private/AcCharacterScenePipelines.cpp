#include "AcCharacterScenePipelines.h"

#include "AcBridgeLog.h"
#include "Logging/LogMacros.h"

/** What compiles is asked for by tasks, and what waited for it is drawn a frame after it is done. */
static constexpr int32 LeastQuietFrames = 4;
/** Nobody waits for the place, so it stays out of sight far longer than a portal would hold (AcTeleportGateReadiness.cpp);
 *  this is only for a driver that never finishes. */
static constexpr double LongestPlaceCompileSeconds = 90.0;

bool FAcCharacterScenePipelines::Update(uint32 Pending, bool bOthersReady, double NowSeconds)
{
	if (!bOthersReady)
	{
		WaitSeconds = 0.0;
		QuietFrames = 0;
		bGaveUp = false;
		return false;
	}
	WaitSeconds = WaitSeconds > 0.0 ? WaitSeconds : NowSeconds;
	QuietFrames = Pending == 0 ? QuietFrames + 1 : 0;
	if (QuietFrames >= LeastQuietFrames)
	{
		return true;
	}
	if (NowSeconds - WaitSeconds < LongestPlaceCompileSeconds)
	{
		return false;
	}
	if (!bGaveUp)
	{
		bGaveUp = true;
		UE_LOG(LogAcBridge, Warning, TEXT("Character scene: %u pipelines still compiling after %.0f s; shown without them"),
			Pending, LongestPlaceCompileSeconds);
	}
	return true;
}
