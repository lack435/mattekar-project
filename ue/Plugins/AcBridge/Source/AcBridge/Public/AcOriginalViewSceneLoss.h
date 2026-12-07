#pragma once

#include "HAL/Platform.h"

namespace AcOriginalView
{
	// #5734: how long Original View keeps its last frame while its scene is not ready. A camera change into a room
	// still streaming, or a cold room load, leaves a few frames without the viewer's room; only a loss that lasts
	// both this long and this many frames (so one long hitch cannot end it) returns to Remastered.
	class FSceneLossGrace final
	{
	public:
		static constexpr double GraceSeconds = 2.0;
		static constexpr uint32 GraceFrames = 10;
		/** Whether the scene counts as lost after this frame's result. Only a scene waiting on content (bAwaitingContent)
		 *  gets the grace; out of world, or with no view or target to show the last frame on, it is lost at once. */
		bool Observe(bool bReady, bool bAwaitingContent, bool bInWorld, double Now);
		void Reset();
		double GetLostSeconds(double Now) const { return FirstLoss < 0.0 ? 0.0 : Now - FirstLoss; }

	private:
		double FirstLoss = -1.0;
		uint32 LostFrames = 0;
	};
}
