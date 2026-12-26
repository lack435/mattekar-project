#include "AcDistanceFieldRebuild.h"

#include "AcBridgeLog.h"
#include "Containers/Ticker.h"
#include "HAL/IConsoleManager.h"
#include "Math/UnrealMathUtility.h"

// The tunnel stays opaque for 0.99 s from the request (kInboundCollapseSeconds). The fields have loaded within
// this, and the rest is for the light to settle.
static constexpr float ArrivalDelaySeconds = 0.6f;
static constexpr float LateFieldDelaySeconds = 0.6f;
// A first visit attaches a block every second or two while its fields are built.
static constexpr float LateFieldGapSeconds = 5.0f;

static FTSTicker::FDelegateHandle TickHandle;
// Seconds left; negative when nothing waits.
static float ArrivalWait = -1.0f;
static float LateFieldWait = -1.0f;
static float GapLeft = 0.0f;
static int32 RebuildCount = 0;

static void Rebuild(const TCHAR* Reason)
{
	// The renderer clears it after the next update.
	if (IConsoleVariable* ForceUpdateOnce =
		IConsoleManager::Get().FindConsoleVariable(TEXT("r.AOGlobalDistanceFieldForceUpdateOnce")))
	{
		ForceUpdateOnce->Set(1, ECVF_SetByCode);
		++RebuildCount;
		UE_LOG(LogAcBridge, Verbose, TEXT("Lumen: rebuilt the global distance field (%s, %d so far)"), Reason, RebuildCount);
	}
	GapLeft = LateFieldGapSeconds;
	// A late field still waiting came less than its delay ago: its finer levels may not have loaded for this
	// rebuild, so it keeps its own.
	if (LateFieldWait >= 0.0f)
	{
		LateFieldWait = FMath::Max(LateFieldWait, GapLeft);
	}
}

// Counts Wait down and says whether it ran out in this tick.
static bool CountDown(float& Wait, float DeltaSeconds)
{
	if (Wait < 0.0f)
	{
		return false;
	}
	Wait -= DeltaSeconds;
	return Wait < 0.0f;
}

static bool TickRebuild(float DeltaSeconds)
{
	GapLeft = FMath::Max(0.0f, GapLeft - DeltaSeconds);
	const bool bArrivalDue = CountDown(ArrivalWait, DeltaSeconds);
	const bool bLateFieldDue = CountDown(LateFieldWait, DeltaSeconds);
	if (bArrivalDue || bLateFieldDue)
	{
		Rebuild(bArrivalDue ? TEXT("arrival") : TEXT("late field"));
	}
	if (ArrivalWait < 0.0f && LateFieldWait < 0.0f && GapLeft <= 0.0f)
	{
		TickHandle.Reset();
		return false;
	}
	return true;
}

static void StartTicking()
{
	if (!TickHandle.IsValid())
	{
		TickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&TickRebuild));
	}
}

namespace AcDistanceFieldRebuild
{
	void RequestForArrival()
	{
		ArrivalWait = ArrivalDelaySeconds;
		// It serves every field that attached under the cover too.
		LateFieldWait = -1.0f;
		StartTicking();
	}

	void RequestForLateField()
	{
		LateFieldWait = FMath::Max(LateFieldDelaySeconds, GapLeft);
		StartTicking();
	}

	void Shutdown()
	{
		ArrivalWait = -1.0f;
		LateFieldWait = -1.0f;
		GapLeft = 0.0f;
		if (TickHandle.IsValid())
		{
			FTSTicker::GetCoreTicker().RemoveTicker(TickHandle);
			TickHandle.Reset();
		}
	}

	int32 GetRebuildCount()
	{
		return RebuildCount;
	}
}
