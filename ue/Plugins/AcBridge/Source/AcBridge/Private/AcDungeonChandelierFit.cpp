#include "AcDungeonChandelierFit.h"

#include "AcDungeonSpaces.h"
#include "AcChandelierChain.h"
#include "AcPrefabLightSlotComponent.h"
#include "GameFramework/Actor.h"

namespace
{
	struct FCandidate
	{
		uint64 Placement;
		double DistanceSquared;
	};

	struct FSlot
	{
		TWeakObjectPtr<UAcPrefabLightSlotComponent> Owner;
		TArray<FCandidate> Candidates;
		bool bReady = false;
	};

	struct FPlacement
	{
		TWeakObjectPtr<AActor> Actor;
		uint64 Key;
		bool bSuppressed = false;
	};
}

// Only streamed chandelier actors and opted-in recipe slots participate. All
// access is on the game thread. Each PIE world resolves its own placements.
static TArray<FSlot> ChandelierSlots;
static TArray<FPlacement> RetailChandeliers;

static uint64 PlacementKey(uint32 CellId, int32 Index)
{
	return (static_cast<uint64>(CellId) << 32) | static_cast<uint32>(Index);
}

static void ResolveChandeliers(UWorld* World)
{
	ChandelierSlots.RemoveAll([](const FSlot& Slot) { return !Slot.Owner.IsValid(); });
	RetailChandeliers.RemoveAll([](const FPlacement& Placement) { return !Placement.Actor.IsValid(); });
	struct FPair
	{
		const UAcPrefabLightSlotComponent* Slot;
		FCandidate Candidate;
	};
	TArray<FPair> Pairs;
	for (const FSlot& Slot : ChandelierSlots)
	{
		if (Slot.bReady && Slot.Owner->GetWorld() == World)
		{
			for (const FCandidate& Candidate : Slot.Candidates) { Pairs.Add({Slot.Owner.Get(), Candidate}); }
		}
	}
	// Shortest plate-to-plate distance first. Stable ties and native records
	// make the same assignment regardless of which retail actors have streamed.
	Pairs.Sort([](const FPair& A, const FPair& B)
	{
		if (A.Candidate.DistanceSquared != B.Candidate.DistanceSquared) { return A.Candidate.DistanceSquared < B.Candidate.DistanceSquared; }
		if (A.Slot->GetAnchorCell() != B.Slot->GetAnchorCell()) { return A.Slot->GetAnchorCell() < B.Slot->GetAnchorCell(); }
		if (A.Slot->GetSlotId() != B.Slot->GetSlotId()) { return A.Slot->GetSlotId() < B.Slot->GetSlotId(); }
		return A.Candidate.Placement < B.Candidate.Placement;
	});
	TSet<const UAcPrefabLightSlotComponent*> Assigned;
	TSet<uint64> Claimed;
	for (const FPair& Pair : Pairs)
	{
		if (Assigned.Contains(Pair.Slot) || Claimed.Contains(Pair.Candidate.Placement)) { continue; }
		Assigned.Add(Pair.Slot);
		Claimed.Add(Pair.Candidate.Placement);
	}
	for (FPlacement& Placement : RetailChandeliers)
	{
		AActor* Actor = Placement.Actor.Get();
		if (Actor->GetWorld() != World) { continue; }
		const bool bClaimed = Claimed.Contains(Placement.Key);
		if (bClaimed != Placement.bSuppressed && !(bClaimed && Actor->IsHidden()))
		{
			Actor->SetActorHiddenInGame(bClaimed);
			Placement.bSuppressed = bClaimed;
		}
	}
}

void AcDungeonChandelierFit::Bind(UAcPrefabLightSlotComponent& Slot, const FVector& PlateAcPos, uint32 Setup,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	const uint32 CellId = Slot.GetAnchorCell();
	TArray<uint16> Room{static_cast<uint16>(CellId)};
	FSlot Fit{&Slot, {}};
	for (int32 Index = 0; Index < Room.Num(); ++Index)
	{
		const uint16 CellIndex = Room[Index];
		const FAcEnvCell* Bay = FindCell(CellIndex);
		if (!Bay) { continue; }
		for (int32 StaticIndex = 0; StaticIndex < Bay->Statics.Num(); ++StaticIndex)
		{
			const FAcScenePlacement& Static = Bay->Statics[StaticIndex];
			if (Static.ModelId != Setup) { continue; }
			const uint64 Key = PlacementKey((CellId & 0xffff0000u) | CellIndex, StaticIndex);
			// The source ring's origin is below its ceiling plate. Both positions
			// are in the same landblock frame, independent of origin rebasing.
			const FVector Plate = Static.AcPos + Static.AcRot.GetNormalized().RotateVector(
				FVector(0, 0, AcChandelierChain::PlateAboveMountCm / 100.0));
			Fit.Candidates.Add({Key, FVector::DistSquared(PlateAcPos, Plate)});
		}
		const AcDungeonSpaces::FCellEdges Edges = AcDungeonSpaces::Classify(*Bay);
		for (const AcDungeonSpaces::FSideEdge& Edge : Edges.Sides)
		{
			if (Edge.Kind == AcDungeonSpaces::EEdge::Open && Edge.HeightMeters >= 5.9f && Edge.OtherCell != 0xffff)
			{
				Room.AddUnique(Edge.OtherCell);
			}
		}
		for (const FAcEnvCellPortal& Portal : Bay->Portals)
		{
			if (!Portal.bHasBounds || Portal.OtherCell == 0xffff) { continue; }
			const FVector Extent = Portal.Max - Portal.Min;
			if (Extent.Z < .05 && Extent.X >= 9.9 && Extent.Y >= 9.9)
			{
				Room.AddUnique(Portal.OtherCell);
			}
		}
	}
	if (!Fit.Candidates.IsEmpty()) { ChandelierSlots.Add(MoveTemp(Fit)); }
}

void AcDungeonChandelierFit::RegisterRetail(AActor& Actor, uint32 CellId, int32 StaticIndex)
{
	RetailChandeliers.Add({&Actor, PlacementKey(CellId, StaticIndex)});
	ResolveChandeliers(Actor.GetWorld());
}

void AcDungeonChandelierFit::SetReady(UAcPrefabLightSlotComponent& Slot, bool bReady)
{
	for (FSlot& Fit : ChandelierSlots)
	{
		if (Fit.Owner.Get() == &Slot && Fit.bReady != bReady)
		{
			Fit.bReady = bReady;
			ResolveChandeliers(Slot.GetWorld());
			return;
		}
	}
}

void AcDungeonChandelierFit::Release(UAcPrefabLightSlotComponent& Slot)
{
	if (ChandelierSlots.RemoveAll([&Slot](const FSlot& Fit) { return Fit.Owner.Get(true) == &Slot; }))
	{
		ResolveChandeliers(Slot.GetWorld());
	}
}
