#include "AcCharacterScenePlaces.h"

void FAcCharacterScenePlaces::Show(const FAcCharacterSceneSpot* Spot)
{
	Shown = Spot;
	Ahead = nullptr;
	Kept.Reset();
}

void FAcCharacterScenePlaces::Want(TConstArrayView<const FAcCharacterSceneSpot*> Spots, int32 AheadCount)
{
	WantedAhead = AheadCount;
	Wanted.Reset();
	for (const FAcCharacterSceneSpot* Spot : Spots)
	{
		Wanted.AddUnique(Spot);
	}
	Kept.RemoveAll([this](const FAcCharacterSceneSpot* Spot) { return !Wanted.Contains(Spot); });
	// One started for the old order stops too, once it is no longer among the first.
	if (const int32 Rank = Wanted.IndexOfByKey(Ahead); Rank == INDEX_NONE || Rank >= WantedAhead)
	{
		Ahead = nullptr;
	}
}

void FAcCharacterScenePlaces::GoTo(const FAcCharacterSceneSpot* Spot, bool bLeftStands)
{
	const FAcCharacterSceneSpot* Left = Shown;
	Shown = Spot;
	Ahead = nullptr;
	Kept.Remove(Shown);
	if (bLeftStands && Left && Left != Shown && Wanted.Contains(Left))
	{
		Kept.AddUnique(Left);
	}
}

bool FAcCharacterScenePlaces::StartAhead()
{
	if (Ahead)
	{
		return false;
	}
	for (const FAcCharacterSceneSpot* Spot : TConstArrayView<const FAcCharacterSceneSpot*>(Wanted).Left(WantedAhead))
	{
		if (Spot != Shown && !Kept.Contains(Spot))
		{
			Ahead = Spot;
			return true;
		}
	}
	return false;
}

void FAcCharacterScenePlaces::FinishAhead()
{
	if (Ahead)
	{
		Kept.AddUnique(Ahead);
		Ahead = nullptr;
	}
}

bool FAcCharacterScenePlaces::DropLast()
{
	int32 Least = INDEX_NONE;
	int32 LeastRank = INDEX_NONE;
	for (int32 Index = 0; Index < Kept.Num(); ++Index)
	{
		const int32 Found = Wanted.IndexOfByKey(Kept[Index]);
		const int32 Rank = Found == INDEX_NONE ? MAX_int32 : Found;
		if (Rank > LeastRank)
		{
			Least = Index;
			LeastRank = Rank;
		}
	}
	if (Least == INDEX_NONE)
	{
		return false;
	}
	Kept.RemoveAt(Least);
	return true;
}

TArray<const FAcCharacterSceneSpot*, TInlineAllocator<6>> FAcCharacterScenePlaces::GetAll() const
{
	TArray<const FAcCharacterSceneSpot*, TInlineAllocator<6>> All;
	All.Add(Shown);
	for (const FAcCharacterSceneSpot* Spot : Kept)
	{
		All.AddUnique(Spot);
	}
	if (Ahead)
	{
		All.AddUnique(Ahead);
	}
	return All;
}
