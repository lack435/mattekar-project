#include "AcTerrainMeshRepQueue.h"

#include "Math/UnrealMathUtility.h"
#include "Misc/ScopeLock.h"

static int32 GetBlockDistanceSquared(uint32 A, uint32 B)
{
	const int32 X = static_cast<int32>((A >> 8) & 0xFF) - static_cast<int32>((B >> 8) & 0xFF);
	const int32 Y = static_cast<int32>(A & 0xFF) - static_cast<int32>(B & 0xFF);
	return X * X + Y * Y;
}

void FAcTerrainMeshRepQueue::Add(uint32 LandblockWord, TUniqueFunction<void()>&& Build)
{
	FScopeLock Lock(&Mutex);
	for (FEntry& Entry : Waiting)
	{
		if (Entry.LandblockWord == LandblockWord)
		{
			Swap(Entry.Build, Build);
			return;
		}
	}
	Waiting.Add(FEntry{LandblockWord, MoveTemp(Build)});
}

void FAcTerrainMeshRepQueue::Update(uint32 PlayerLandblock, TFunctionRef<bool(uint32 LandblockWord)> IsLoaded)
{
	// Freed after the lock: an entry owns its block's whole geometry.
	TArray<FEntry> Dropped;
	FScopeLock Lock(&Mutex);
	Center = PlayerLandblock;
	bHasCenter = true;
	for (int32 Index = Waiting.Num() - 1; Index >= 0; --Index)
	{
		if (!IsLoaded(Waiting[Index].LandblockWord))
		{
			Dropped.Add(MoveTemp(Waiting[Index]));
			Waiting.RemoveAt(Index, EAllowShrinking::No);
		}
	}
}

bool FAcTerrainMeshRepQueue::RunNearest()
{
	FEntry Next;
	{
		FScopeLock Lock(&Mutex);
		if (Waiting.IsEmpty())
		{
			return false;
		}
		int32 Best = 0;
		int32 BestDistance = MAX_int32;
		for (int32 Index = 0; bHasCenter && Index < Waiting.Num(); ++Index)
		{
			const int32 Distance = GetBlockDistanceSquared(Waiting[Index].LandblockWord, Center);
			if (Distance < BestDistance)
			{
				Best = Index;
				BestDistance = Distance;
			}
		}
		Next = MoveTemp(Waiting[Best]);
		Waiting.RemoveAt(Best, EAllowShrinking::No);
	}
	Next.Build();
	return true;
}
