#pragma once

#include "HAL/Platform.h"

/**
 * When Setup may prepare game data folders beside this game (#10296): not at a login, in portal space or in the first
 * minutes at a place, and not while it costs frames. That is measured: every few seconds of work Setup stands still
 * for a moment, and the frames with and without it are compared. Where every frame waits for the game's own threads any
 * other work makes it a little longer (a busy core slows the others), too little for that comparison: there Setup works
 * a fifth of the time, so that most frames are as they were.
 */
class FAcQuietWorkPace final
{
public:
	/** Once a frame while the player is past the server list. bCalm: in the world, out of portal space. bWorking: Setup is at work.
	 * BusySeconds: what the busier of the game and render threads worked in the last frame, without its waits. */
	void Tick(double NowSeconds, bool bCalm, bool bWorking, double BusySeconds);
	bool MayWork() const { return bMayWork; }
	/** The player is back at the server list. */
	void Reset() { *this = FAcQuietWorkPace(); }

	static constexpr double SettleSeconds = 120.0;
	static constexpr double RestSeconds = 600.0;

private:
	struct FFrames
	{
		double Seconds = 0.0;
		int32 Count = 0;
		int32 LongCount = 0;

		void Add(double FrameSeconds);
		double Mean() const { return Count > 0 ? Seconds / Count : 0.0; }
	};
	void BeginSpan(double NowSeconds, bool bWork);
	bool WasCostly() const;

	double LastTickSeconds = 0.0;
	double CalmSinceSeconds = -1.0;
	double SpanSinceSeconds = -1.0;
	double RestUntilSeconds = 0.0;
	/** The part of the last moments' frames those threads worked. */
	double BusyShare = 0.0;
	/** The work before the last pause, that pause, and the work now. */
	FFrames Before;
	FFrames Pause;
	FFrames Now;
	int32 CostlyRounds = 0;
	int32 Rests = 0;
	bool bMayWork = false;
};
