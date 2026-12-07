#include "AcOriginalViewSceneLoss.h"

void AcOriginalView::FSceneLossGrace::Reset()
{
	FirstLoss = -1.0;
	LostFrames = 0;
}

bool AcOriginalView::FSceneLossGrace::Observe(bool bReady, bool bAwaitingContent, bool bInWorld, double Now)
{
	if (bReady)
	{
		Reset();
		return false;
	}
	if (!bInWorld || !bAwaitingContent)
	{
		return true;
	}
	if (FirstLoss < 0.0)
	{
		FirstLoss = Now;
	}
	++LostFrames;
	return Now - FirstLoss >= GraceSeconds && LostFrames >= GraceFrames;
}
