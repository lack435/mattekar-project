#include "Kit/AcUiDeferredRebuild.h"

#include "Framework/Application/SlateApplication.h"
#include "UObject/Object.h"

FAcUiDeferredRebuild::~FAcUiDeferredRebuild()
{
	Cancel();
}

bool FAcUiDeferredRebuild::DeferWhileRoutingInput(UObject& Owner, TFunction<void()> Rebuild)
{
	if (!FSlateApplication::IsInitialized() || !FSlateApplication::Get().IsProcessingInput())
	{
		// A rebuild now covers one kept from an earlier event.
		Cancel();
		return false;
	}
	PendingRebuild = MoveTemp(Rebuild);
	if (!TickerHandle.IsValid())
	{
		// Bound weakly to Owner, whose member this is: a closed and collected window runs nothing.
		TickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(&Owner,
			[this](float DeltaTime)
			{
				(void)DeltaTime;
				TickerHandle.Reset();
				TFunction<void()> Kept = MoveTemp(PendingRebuild);
				PendingRebuild = nullptr;
				if (Kept)
				{
					Kept();
				}
				return false;
			}));
	}
	return true;
}

void FAcUiDeferredRebuild::Cancel()
{
	if (TickerHandle.IsValid())
	{
		FTSTicker::RemoveTicker(TickerHandle);
		TickerHandle.Reset();
	}
	PendingRebuild = nullptr;
}
