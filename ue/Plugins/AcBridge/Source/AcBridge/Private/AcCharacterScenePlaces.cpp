#include "AcCharacterScenePlaces.h"

#include "AcCharacterSceneSpots.h"
#include "Math/UnrealMathUtility.h"

#define LOCTEXT_NAMESPACE "AcCharacterScenePlaces"

/** A place comes up out of the dark in this long. */
static constexpr double PlaceRisesSeconds = 0.5;
/** One left for a place still to be built goes dark in this long: the first of it shows within a tenth of a second. */
static constexpr double PlaceLeavesSeconds = 0.35;

/** Choices closer together than this are of someone still looking for theirs. */
static constexpr double InPassingSeconds = 0.25;

/** A pointer on a choice this long is not on its way over it. */
static constexpr double PointedAtSeconds = 0.15;

double FAcCharacterScenePlaces::AdvanceVeil(double Veil, bool bGoesDark, double Seconds)
{
	return FMath::Clamp(Veil + (bGoesDark ? Seconds / PlaceLeavesSeconds : -Seconds / PlaceRisesSeconds), 0.0, 1.0);
}

bool FAcCharacterScenePlaces::MayBeInPassing(double BeforeSeconds, double AskedSeconds, double Now)
{
	return AskedSeconds - BeforeSeconds < InPassingSeconds && Now - AskedSeconds < InPassingSeconds;
}

FText FAcCharacterScenePlaces::FindName(const FAcCharacterSceneSpot& Spot)
{
	switch (Spot.Landblock)
	{
	case 0xA9B4: return LOCTEXT("Holtburg", "Holtburg");
	case 0x7D64: return LOCTEXT("Yaraq", "Yaraq");
	case 0xDA55: return LOCTEXT("Shoushi", "Shoushi");
	case 0x33D9: return LOCTEXT("Sanamar", "Sanamar");
	case 0x0409: return LOCTEXT("Caul", "Caul");
	case 0x2172: return LOCTEXT("ManaSiphon", "the Mana Siphon");
	case 0x1DB6: return LOCTEXT("Timaru", "Timaru");
	case 0xA21D: return LOCTEXT("LinvakTukal", "Linvak Tukal");
	case 0xD69A: return LOCTEXT("AsheronsCastle", "Asheron's Castle");
	case 0x0806: return LOCTEXT("XaaXiil", "Xaa Xiil");
	case 0x462D: return LOCTEXT("MhoireCastle", "Mhoire Castle");
	case 0xCBCA: return LOCTEXT("OlthoiHive", "the Olthoi hive");
	default: return FText::GetEmpty();
	}
}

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

void FAcCharacterScenePlaces::PointAt(const FAcCharacterSceneSpot* Spot, double Now)
{
	if (Spot != Pointed)
	{
		Pointed = Spot;
		PointedSeconds = Now;
	}
}

const FAcCharacterSceneSpot* FAcCharacterScenePlaces::FindPointedToBuild(double Now) const
{
	// One not wanted would be built, and let go of at the next Want. However far down the list it is, it is built: the
	// number made ready unasked does not bound what the player asks for, as it does not bound the places visited.
	const bool bDue = Pointed && Now - PointedSeconds >= PointedAtSeconds && Pointed != Shown && Pointed != Ahead &&
		!Kept.Contains(Pointed) && Wanted.Contains(Pointed);
	return bDue ? Pointed : nullptr;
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

#undef LOCTEXT_NAMESPACE
