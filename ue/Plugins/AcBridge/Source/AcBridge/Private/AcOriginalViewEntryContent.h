#pragma once

#include "HAL/Platform.h"

namespace AcOriginalView
{
	/**
	 * What one Original View frame drew and what it still waited on, by kind (#7157). The counts are the scene's own
	 * coverage counters, so a kind's draws and pending are not always in the same unit (a drawn mesh can emit several
	 * sections; a pending placement counts once). The comparison is a heuristic: a larger draw count only shows the
	 * view sooner, and the hold's cap bounds the other direction.
	 */
	struct FEntryCoverage
	{
		uint32 TerrainDraws = 0;
		uint32 TerrainPending = 0;
		uint32 StaticDraws = 0;
		uint32 StaticPending = 0;
		uint32 EntityDraws = 0;
		uint32 EntityPending = 0;
	};

	/** The longest an entry keeps the Remastered view up, from the request, for its first frame's content. */
	inline constexpr double MaxEntryContentHoldSeconds = 1.5;

	/**
	 * The kind of content a frame is still mostly missing (more of it streaming than drawn), or nullptr when the frame
	 * shows enough of its world to uncover. A first frame of fog and a few tiles reads as nothing happening (#7157).
	 */
	const TCHAR* FindEntryContentGap(const FEntryCoverage& Coverage);

	/** Whether an entry whose frame lacks Gap keeps waiting: only until HoldDeadline, so content that never arrives
	 *  cannot keep Original View from showing. */
	bool ShouldHoldEntryForContent(const TCHAR* Gap, double Now, double HoldDeadline);
}
