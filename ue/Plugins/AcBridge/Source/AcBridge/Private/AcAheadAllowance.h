#pragma once

#include "HAL/Platform.h"

/**
 * The game-thread time one frame gives to a place built behind the one the player looks at (#9552).
 *
 * Loading, mesh commits, streaming, far hills and ground cover each keep a budget of their own, sized for a frame
 * that has little else to do. Together they made frames of 40 ms and more beside a picture at rest. While a place is
 * built ahead they draw on this one allowance instead: what runs first takes what it needs, and the rest waits for a
 * later frame. Nothing waits for good, as each of them runs out of work before what follows from it can start.
 *
 * Off, which is everywhere but behind a character scene, it limits nothing. Game thread only.
 */
class FAcAheadAllowance final
{
public:
	static constexpr double FrameSeconds = 0.008;
	/** On top of it, half of what the last frame slept away, up to this. */
	static constexpr double MostIdleSeconds = 0.005;

	/** Call between frames: the next one has Seconds to give, or no limit when bAhead is false. */
	static void StartFrame(bool bAhead, double Seconds = FrameSeconds);

	static bool IsOn() { return bOn; }
	/** What is left of the frame's allowance, never below zero; more than any budget when off. */
	static double GetSecondsLeft();
	static bool IsSpent() { return GetSecondsLeft() <= 0.0; }
	/** For a step that can't be split and may take several milliseconds: at least half is left. */
	static bool HasRoomForStep();

	/** Counts its lifetime as spent. One inside another counts once. */
	class FSpend final
	{
	public:
		FSpend();
		~FSpend();
		FSpend(const FSpend&) = delete;
		FSpend& operator=(const FSpend&) = delete;

	private:
		bool bOutermost = false;
	};

private:
	static double GetSpentSeconds();

	static bool bOn;
	static double AllowedSeconds;
	static double SpentSeconds;
	/** When the outermost FSpend began; 0 with none open. */
	static double OpenedSeconds;
};
