#pragma once

#include "Misc/Optional.h"
#include "Templates/SharedPointer.h"

class FAcBridgeReader;
struct FAcFrameContextV2;

namespace AcOriginalView
{
	struct FDatSource;
}

namespace AcCore
{
	struct FRegionCalendar;
}

namespace AcRegionCalendarSource
{
	/**
	 * The region calendar (re/wire/game-time.md) of the DATs Reader's session plays on, a custom server's own: the maps'
	 * dates, the season's Dereth pace and the aurora's nights. Read once per source; null when there is none.
	 */
	const AcCore::FRegionCalendar* FindForSession(const FAcBridgeReader* Reader);

	/** The calendar of Source's portal DAT, read again when the source or its region record changes. The pointer is good until then. */
	const AcCore::FRegionCalendar* FindIn(const AcOriginalView::FDatSource& Source);

	/**
	 * The frame's synchronized game time: the client's Timer::cur_time from the bridge, or the native session's own
	 * synchronized clock; unset before it is known.
	 */
	TOptional<double> ReadGameTime(const FAcFrameContextV2& Ctx);
}

#if WITH_DEV_AUTOMATION_TESTS
/** Stand a fixture calendar (or none) in for the session's, and go back to reading its DAT. */
struct FAcRegionCalendarSourceTestAccess
{
	static void Set(const TSharedPtr<const AcCore::FRegionCalendar>& Calendar);
	static void Reset();
};
#endif
