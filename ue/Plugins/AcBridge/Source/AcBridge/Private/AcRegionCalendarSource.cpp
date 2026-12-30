#include "AcRegionCalendarSource.h"

#include "AcBridgeLog.h"
#include "AcCore/AcDatContainer.h"
#include "AcCore/AcDatRegionCalendar.h"
#include "AcFrameContext.h"
#include "AcOriginalViewDatSource.h"
#include "ac_bridge_protocol.h"
#include "Templates/SharedPointer.h"

#if WITH_DEV_AUTOMATION_TESTS
static TSharedPtr<const AcCore::FRegionCalendar> GRegionCalendarFixture;
static bool GbRegionCalendarFixture = false;
#endif

const AcCore::FRegionCalendar* AcRegionCalendarSource::FindForSession(const FAcBridgeReader* Reader)
{
#if WITH_DEV_AUTOMATION_TESTS
	if (GbRegionCalendarFixture)
	{
		return GRegionCalendarFixture.Get();
	}
#endif
	return FindIn(AcOriginalView::FDatSource::Resolve(Reader));
}

const AcCore::FRegionCalendar* AcRegionCalendarSource::FindIn(const AcOriginalView::FDatSource& Source)
{
	static AcOriginalView::FDatSourceTracker Tracker;
	static AcCore::FRegionCalendar Calendar;
	static bool bRead = false;
	if (Tracker.Refresh(Source))
	{
		AcCore::FDatContainer Portal;
		bRead = Source.Open(Portal, TEXT("client_portal.dat")) && AcCore::ReadDatRegionCalendar(Portal, Calendar);
		if (!bRead && !Source.Directory.IsEmpty())
		{
			UE_LOG(LogAcBridge, Warning, TEXT("No region calendar in the session's portal DAT in '%s'; no Dereth date."),
				*Source.Directory);
		}
	}
	return bRead ? &Calendar : nullptr;
}

TOptional<double> AcRegionCalendarSource::ReadGameTime(const FAcFrameContextV2& Ctx)
{
	// The bridge publishes the client's Timer::cur_time, the clock its GameTime runs on (synchronized to the server's);
	// the native session publishes its own synchronized clock.
	const AcLighting* Lighting = Ctx.Frame ? &Ctx.Frame->header.lighting : nullptr;
	if (!Lighting || (Lighting->flags & AC_LIGHTING_STATE_VALID) == 0u || !FMath::IsFinite(Lighting->game_time))
	{
		return {};
	}
	return Lighting->game_time;
}

#if WITH_DEV_AUTOMATION_TESTS
void FAcRegionCalendarSourceTestAccess::Set(const TSharedPtr<const AcCore::FRegionCalendar>& Calendar)
{
	GRegionCalendarFixture = Calendar;
	GbRegionCalendarFixture = true;
}

void FAcRegionCalendarSourceTestAccess::Reset()
{
	GRegionCalendarFixture.Reset();
	GbRegionCalendarFixture = false;
}
#endif
