#include "AcWinterRoofSnow.h"

#include "AcBridgeLog.h"
#include "Components/StaticMeshComponent.h"
#include "GameFramework/Actor.h"
#include "Templates/Tuple.h"

// Which roofs wear a slab where a town has more of them than the triangle budget pays for (#9550, #9561): the nearest.
// In play the player walks, so the choice has a margin, and what comes or goes fades. Many finishes have no snow of
// their own to fade into, so a far slab is drawn coarsely: then even Shoushi's fit, and few ever give way.
/** A slab gives way in play only to one this much nearer, so walking back and forth does not swap two roofs. */
static constexpr double GivesWayMarginCm = 1500.0;
/** And never while it stands nearer to the player than this. */
static constexpr double NeverGivesWayCm = 4000.0;

void UAcWinterRoofSnow::MeasureViews(const FVector& Viewer, TConstArrayView<FVector> OtherViewers)
{
	ViewCount = 1 + OtherViewers.Num();
	for (TPair<uint32, FPlacement>& Pair : Placements)
	{
		FPlacement& Placement = Pair.Value;
		const AActor* Actor = Placement.Actor.Get();
		Placement.View = 0;
		Placement.Location = Actor ? Actor->GetActorLocation() : FVector(FVector::ZeroVector);
		Placement.DistanceSquared = Actor ? FVector::DistSquared2D(Viewer, Actor->GetActorLocation()) : MAX_dbl;
		for (int32 Index = 0; Actor && Index < OtherViewers.Num(); ++Index)
		{
			const double Distance = FVector::DistSquared2D(OtherViewers[Index], Actor->GetActorLocation());
			if (Distance < Placement.DistanceSquared)
			{
				Placement.View = Index + 1;
				Placement.DistanceSquared = Distance;
			}
		}
	}
}

UAcWinterRoofSnow::FViewUse UAcWinterRoofSnow::GetViewUse(int32 View) const
{
	if (ViewCount == 1) { return {ResidentTriangles, ResidentSlabs}; }
	FViewUse Use;
	for (const TPair<uint32, FPlacement>& Pair : Placements)
	{
		if (Pair.Value.View == View && Pair.Value.State == EState::Built)
		{
			Use.Triangles += Pair.Value.Triangles;
			++Use.Slabs;
		}
	}
	return Use;
}

bool UAcWinterRoofSnow::FPlacement::ComesBefore(const FPlacement& Other) const
{
	// Keys follow the order the town was built in, so they must not decide between two roofs equally far away.
	return MakeTuple(DistanceSquared, Location.X, Location.Y, Location.Z, Seed) <
		MakeTuple(Other.DistanceSquared, Other.Location.X, Other.Location.Y, Other.Location.Z, Other.Seed);
}

bool UAcWinterRoofSnow::KeepsPlaceFrom(const FPlacement& Resident, const FPlacement& Newcomer) const
{
	// One that needs more room of its own (UpdateDetail) does not make way for itself.
	if (&Resident == &Newcomer) { return true; }
	if (bUnseen) { return Resident.ComesBefore(Newcomer); }
	const double GivesWayAt = FMath::Max(NeverGivesWayCm, FMath::Sqrt(Newcomer.DistanceSquared) + GivesWayMarginCm);
	return Resident.DistanceSquared < FMath::Square(GivesWayAt);
}

UAcWinterRoofSnow::FResidents UAcWinterRoofSnow::FindResidents() const
{
	FResidents Residents;
	for (const TPair<uint32, FPlacement>& Pair : Placements)
	{
		// Tick removes one whose actor is gone.
		if (Pair.Value.State == EState::Built && Pair.Value.Actor.IsValid()) { Residents.Add(&Pair.Value); }
	}
	return Residents;
}

UAcWinterRoofSnow::FViewUse UAcWinterRoofSnow::GetUseBefore(const FPlacement& Placement, const FResidents& Residents) const
{
	FViewUse Use;
	for (const FPlacement* Resident : Residents)
	{
		// One dropped since they were gathered counts no more.
		if (Resident->State == EState::Built && Resident->View == Placement.View && KeepsPlaceFrom(*Resident, Placement))
		{
			Use.Triangles += Resident->Triangles;
			++Use.Slabs;
		}
	}
	return Use;
}

void UAcWinterRoofSnow::UpdateDetail(FPlacement& Placement, int32 TriangleBudget)
{
	if (Placement.FarTriangles <= 0) { return; }
	const bool bFar = Placement.Triangles == Placement.FarTriangles;
	const bool bWantsFar = Placement.DistanceSquared > FMath::Square(bFar ? FineWithinCm : CoarseBeyondCm);
	if (bFar == bWantsFar) { return; }
	const int32 Extra = (bWantsFar ? Placement.FarTriangles : Placement.FullTriangles) - Placement.Triangles;
	if (Extra > 0 && !MakeRoom(Placement, Extra, TriangleBudget)) { return; }
	Placement.Triangles += Extra;
	ResidentTriangles += Extra;
	if (UStaticMeshComponent* Slab = Placement.Slab.Get()) { Slab->SetForcedLodModel(bWantsFar ? 2 : 1); }
}

void UAcWinterRoofSnow::ReleaseBudget(uint32 Key, const FPlacement& Placement)
{
	PowderSites.Remove(Key);
	ResidentTriangles -= Placement.Triangles;
	--ResidentSlabs;
}

void UAcWinterRoofSnow::DropSlab(uint32 Key, FPlacement& Placement)
{
	Placement.SetCoverWeight(0.0f);
	Placement.SetInteriorHidden(false);
	if (UStaticMeshComponent* Slab = Placement.Slab.Get()) { Slab->DestroyComponent(); }
	Placement.Slab.Reset();
	Placement.CapturedComponents.Reset();
	Placement.bUsedShellFallback = false;
	if (Placement.State == EState::Built) { ReleaseBudget(Key, Placement); }
	Placement.State = EState::Settling;
	Placement.MaxRetryTriangles = MAX_int32;
}

bool UAcWinterRoofSnow::MakeRoom(const FPlacement& Placement, int32 Triangles, int32 TriangleBudget)
{
	// Roofs finish in any order: only the distance may decide which stay bare, or a place looks different each time.
	// One already up that wants its finer mesh needs no further slab.
	const int32 SlabLimit = Placement.State == EState::Built ? MaxSlabs + 1 : MaxSlabs;
	const FViewUse Before = GetUseBefore(Placement, FindResidents());
	if (Before.Triangles + Triangles > TriangleBudget || Before.Slabs >= SlabLimit) { return false; }
	FViewUse Use = GetViewUse(Placement.View);
	while (Use.Triangles + Triangles > TriangleBudget || Use.Slabs >= SlabLimit)
	{
		TPair<uint32, FPlacement>* Last = nullptr;
		for (TPair<uint32, FPlacement>& Pair : Placements)
		{
			if (Pair.Value.State == EState::Built && Pair.Value.View == Placement.View &&
				(!Last || Last->Value.ComesBefore(Pair.Value)))
			{
				Last = &Pair;
			}
		}
		if (!Last) { break; }
		FPlacement& Farthest = Last->Value;
		UE_LOG(LogAcWorldStream, Verbose, TEXT("Winter roof gives way %s at %.1f m to one at %.1f m: %d triangles, unseen=%d"),
			*GetNameSafe(Farthest.Actor.Get()), FMath::Sqrt(Farthest.DistanceSquared) / 100.0,
			FMath::Sqrt(Placement.DistanceSquared) / 100.0, Farthest.Triangles, bUnseen);
		if (bUnseen)
		{
			DropSlab(Last->Key, Farthest);
			Farthest.MaxRetryTriangles = FMath::Max(0, TriangleBudget - Farthest.Triangles);
		}
		else
		{
			// It leaves the budget now and the roof once it has faded, so for that time both are drawn.
			ReleaseBudget(Last->Key, Farthest);
			Farthest.State = EState::Leaving;
			bHoldsSlabs = true;
		}
		Use.Triangles -= Farthest.Triangles;
		--Use.Slabs;
	}
	return true;
}
