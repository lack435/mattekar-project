#include "AcQuietWorkPace.h"

#include "AcBridgeLog.h"
#include "Math/UnrealMathUtility.h"

static constexpr double WorkSeconds = 20.0;
static constexpr double PauseSeconds = 5.0;
/** Over this share of the frame the frame waits for the thread: 0.99 against 0.52 where it waits for the graphics card. */
static constexpr double BoundShare = 0.9;
static constexpr double ShareSeconds = 2.0;
/** Setup hears of a change a moment later; those frames count for neither side. */
static constexpr double TurnSeconds = 1.0;
static constexpr double LongFrameSeconds = 0.05;
/** The player moves meanwhile, so one costly round says little. */
static constexpr int32 CostlyRoundLimit = 3;
static constexpr int32 RestLimit = 2;

void FAcQuietWorkPace::FFrames::Add(double FrameSeconds)
{
	Seconds += FrameSeconds;
	++Count;
	LongCount += FrameSeconds > LongFrameSeconds ? 1 : 0;
}

void FAcQuietWorkPace::BeginSpan(double NowSeconds, bool bWork)
{
	SpanSinceSeconds = NowSeconds;
	bMayWork = bWork;
}

bool FAcQuietWorkPace::WasCostly() const
{
	if (Before.Count == 0 || Pause.Count == 0 || Now.Count == 0)
	{
		return false;
	}
	// Slower than in the pause both before and after it: a change of scene is on one side only.
	const bool bSlower = FMath::Min(Before.Mean(), Now.Mean()) > Pause.Mean() * 1.05 + 0.0002;
	const double LongWithWork = (Before.LongCount + Now.LongCount) / (Before.Seconds + Now.Seconds);
	const double LongWithout = Pause.LongCount / Pause.Seconds;
	return bSlower || LongWithWork > LongWithout * 3.0 + 0.2;
}

void FAcQuietWorkPace::Tick(double NowSeconds, bool bCalm, bool bWorking, double BusySeconds)
{
	const double FrameSeconds = NowSeconds - LastTickSeconds;
	LastTickSeconds = NowSeconds;
	if (FrameSeconds > 0.0)
	{
		BusyShare += (FMath::Min(BusySeconds / FrameSeconds, 1.0) - BusyShare) * FMath::Min(FrameSeconds / ShareSeconds, 1.0);
	}
	if (!bCalm)
	{
		CalmSinceSeconds = SpanSinceSeconds = -1.0;
		CostlyRounds = 0;
		bMayWork = false;
		return;
	}
	if (CalmSinceSeconds < 0.0)
	{
		CalmSinceSeconds = NowSeconds;
	}
	if (NowSeconds - CalmSinceSeconds < SettleSeconds || NowSeconds < RestUntilSeconds || Rests >= RestLimit)
	{
		bMayWork = false;
		return;
	}
	if (!bWorking || SpanSinceSeconds < 0.0)
	{
		Before = Pause = Now = FFrames();
		BeginSpan(NowSeconds, true);
		return;
	}
	const double SpanSeconds = NowSeconds - SpanSinceSeconds;
	if (SpanSeconds >= TurnSeconds)
	{
		(bMayWork ? Now : Pause).Add(FrameSeconds);
	}
	if (SpanSeconds < (bMayWork != (BusyShare > BoundShare) ? WorkSeconds : PauseSeconds))
	{
		return;
	}
	if (!bMayWork)
	{
		BeginSpan(NowSeconds, true);
		return;
	}
	CostlyRounds = WasCostly() ? CostlyRounds + 1 : 0;
	if (CostlyRounds >= CostlyRoundLimit)
	{
		UE_LOG(LogAcUi, Log, TEXT("Lobby: Setup's folder work costs frames (%.1f ms a frame, %.1f ms without; %d long ones); it rests"),
			Now.Mean() * 1000.0, Pause.Mean() * 1000.0, Before.LongCount + Now.LongCount);
		++Rests;
		CostlyRounds = 0;
		RestUntilSeconds = NowSeconds + RestSeconds;
		SpanSinceSeconds = -1.0;
		bMayWork = false;
		return;
	}
	Before = Now;
	Pause = Now = FFrames();
	BeginSpan(NowSeconds, false);
}
