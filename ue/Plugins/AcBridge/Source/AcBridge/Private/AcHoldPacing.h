#pragma once

#include "HAL/Platform.h"

// Pacing for the work that readies a destination while a loading hold covers the world (#4480).
//
// That work is budgeted per frame (a few ms of spawning per streaming system, N outfit builds, the
// engine's async-loading slice), so its throughput follows the frame rate. A player's Frame Rate
// Limit stretches every frame: at 10 fps the hold did a sixth of the work per second it does at 60 fps
// and a 4 s load took 38 s. The limit is the player's choice (power, heat, noise) and stays; instead,
// while a hold covers the world, each budget is multiplied by how many reference frames one limited
// frame spans, so the hold does about the same work per second at any limit. The limited frame spends
// most of its time asleep in the limiter, so the larger slice costs no extra rendered frames.
//
// The scale follows the limit, not the measured frame time: a slow machine with no limit keeps the
// budgets it has today (scaling by measured time would lengthen its frames, which would raise the
// scale again). Under a limit the frame is never shorter than the limit's period, so the scale does
// not feed back on itself either.
namespace AcHoldPacing
{
	// The frame rate the per-frame hold budgets were tuned at.
	inline constexpr float ReferenceFramesPerSecond = 60.0f;
	// Bounds one frame's slice under a very low limit (or an editor throttled in the background).
	inline constexpr double MaximumBudgetScale = 8.0;
	// How much more of a frame a covered scene's build takes.
	inline constexpr double CoveredSceneScale = 2.0;
	// The same for loading its assets, which is what the largest places wait for.
	inline constexpr double CoveredLoadScale = 4.0;
	// The same for the runtime caches' commits, whose results the scene's own slices then place.
	inline constexpr double CoveredCacheScale = 2.0;

	// How many reference frames of hold work one frame does under FrameRateLimit (t.MaxFPS, 0 = no
	// limit): 1 with no limit or a limit at or above the reference rate, up to MaximumBudgetScale.
	// Always 1 when ac.hold.FrameTimeBudgets is 0.
	double GetBudgetScaleForFrameRateLimit(float FrameRateLimit);
	// GetBudgetScaleForFrameRateLimit for the engine's current t.MaxFPS.
	double GetBudgetScale();

	// The scale behind character select (#9476), larger while a loading screen covers what is built (bCovered).
	double GetSceneBudgetScale(bool bCovered);
	double GetSceneLoadScale(bool bCovered);

	// The runtime caches' scale in one frame: a covered character scene's, else the loading hold's (HoldScale).
	double GetCacheCommitScale(bool bSceneCovered, double HoldScale);
	double ScaleSeconds(double Seconds, double Scale);
	// Never below Count, so a scale of 1 keeps a cap exactly as it was.
	int32 ScaleCount(int32 Count, double Scale);
}
