#include "AcOriginalViewEntryContent.h"

/** Whether more of one kind of content is still streaming than the frame drew of it. */
static bool IsMostlyMissing(uint32 Draws, uint32 Pending)
{
	return Pending > Draws;
}

const TCHAR* AcOriginalView::FindEntryContentGap(const FEntryCoverage& Coverage)
{
	if (IsMostlyMissing(Coverage.TerrainDraws, Coverage.TerrainPending))
	{
		return TEXT("landscape");
	}
	if (IsMostlyMissing(Coverage.StaticDraws, Coverage.StaticPending))
	{
		return TEXT("statics");
	}
	if (IsMostlyMissing(Coverage.EntityDraws, Coverage.EntityPending))
	{
		return TEXT("entities");
	}
	return nullptr;
}

bool AcOriginalView::ShouldHoldEntryForContent(const TCHAR* Gap, double Now, double HoldDeadline)
{
	return Gap && Now < HoldDeadline;
}
