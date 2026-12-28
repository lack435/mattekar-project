#include "MattekarMapSubsystem.h"

// The Map's Recall list (#10120): the map's bridge domain says each frame which recalls it offers, and sends the one chosen.

void UMattekarMapSubsystem::SetRecalls(TArray<EAcMapRecall> InRecalls)
{
	Recalls = MoveTemp(InRecalls);
	if (PendingRecall && !Recalls.Contains(*PendingRecall))
	{
		PendingRecall.Reset();
	}
}

bool UMattekarMapSubsystem::RequestRecall(EAcMapRecall Recall)
{
	if (!Recalls.Contains(Recall))
	{
		return false;
	}
	PendingRecall = Recall;
	return true;
}

TOptional<EAcMapRecall> UMattekarMapSubsystem::ConsumeRecallRequest()
{
	const TOptional<EAcMapRecall> Taken = PendingRecall;
	PendingRecall.Reset();
	return Taken;
}

void UMattekarMapSubsystem::FinishRecall(bool bSent)
{
	if (bSent)
	{
		CloseMap();
		return;
	}
	SetMarkerPlayerMessage(NSLOCTEXT("MattekarMap", "RecallNotSent", "The recall could not be sent. Try again.").ToString(),
		true);
}
