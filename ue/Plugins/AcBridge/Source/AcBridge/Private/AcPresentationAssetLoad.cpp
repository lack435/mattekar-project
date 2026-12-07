#include "Util/AcPresentationAssetLoad.h"
#include "Engine/AssetManager.h"
#include "Math/UnrealMathUtility.h"

namespace
{
	struct FActivePresentationAssetRegistry
	{
		static constexpr int32 MinCompactThreshold = 64;
		TArray<TWeakPtr<FStreamableHandle>> Handles;
		int32 NextCompactThreshold = MinCompactThreshold;
	};
}

static FActivePresentationAssetRegistry& ActivePresentationAssetRegistry()
{
	static FActivePresentationAssetRegistry Registry;
	return Registry;
}

void FAcPresentationAssetLoad::Request(const TArray<FSoftObjectPath>& Paths)
{
	if (bRequested) { return; }
	bRequested = true;
	Handle = UAssetManager::GetStreamableManager().RequestAsyncLoad(Paths, FStreamableDelegate());
	if (Handle.IsValid() && !Handle->HasLoadCompleted() && !Handle->WasCanceled() && IsInGameThread())
	{
		FActivePresentationAssetRegistry& Registry = ActivePresentationAssetRegistry();
		if (Registry.Handles.Num() >= Registry.NextCompactThreshold)
		{
			Registry.Handles.RemoveAllSwap([](const TWeakPtr<FStreamableHandle>& Weak)
			{
				const TSharedPtr<FStreamableHandle> Pinned = Weak.Pin();
				return !Pinned.IsValid() || !Pinned->IsActive() || Pinned->HasLoadCompleted() || Pinned->WasCanceled();
			});
			// Geometric threshold keeps compaction O(1) amortized during large streaming bursts.
			Registry.NextCompactThreshold = FMath::Max(
				FActivePresentationAssetRegistry::MinCompactThreshold, Registry.Handles.Num() * 2);
		}
		Registry.Handles.Add(Handle);
	}
}

bool FAcPresentationAssetLoad::IsComplete() const
{
	return bRequested && (!Handle || Handle->HasLoadCompleted() || Handle->WasCanceled());
}

void FAcPresentationAssetLoad::Reset()
{
	if (Handle) { Handle->CancelHandle(); }
	Handle.Reset();
	bRequested = false;
}

void FAcPresentationAssetLoad::CancelAllActive()
{
	check(IsInGameThread());
	FActivePresentationAssetRegistry& Registry = ActivePresentationAssetRegistry();
	for (const TWeakPtr<FStreamableHandle>& Weak : Registry.Handles)
	{
		if (const TSharedPtr<FStreamableHandle> Pinned = Weak.Pin())
		{
			if (Pinned->IsActive() && !Pinned->HasLoadCompleted() && !Pinned->WasCanceled())
			{
				Pinned->CancelHandle();
			}
		}
	}
	Registry.Handles.Reset();
	Registry.NextCompactThreshold = FActivePresentationAssetRegistry::MinCompactThreshold;
}
