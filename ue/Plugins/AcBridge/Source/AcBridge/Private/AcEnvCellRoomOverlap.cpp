#include "AcEnvCellRoomOverlap.h"
#include "AcWorldStreamerTypes.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"

// A metre clears a shared wall, a doorway's reveal and the depth nudge.
static constexpr double MinimumDepthCm = 100.0;

// Two oriented boxes run into each other when, on every separating axis (each box's three face
// axes and their nine cross products), their projections overlap by more than MinimumDepth.
static bool RoomsInterpenetrate(const FTransform& FrameA, const FBox& LocalA, const FTransform& FrameB,
	const FBox& LocalB, double MinimumDepth)
{
	const auto Corners = [](const FTransform& Frame, const FBox& Local)
	{
		TArray<FVector, TInlineAllocator<8>> Result;
		for (int32 Index = 0; Index < 8; ++Index)
		{
			Result.Add(Frame.TransformPosition(FVector(Index & 1 ? Local.Max.X : Local.Min.X,
				Index & 2 ? Local.Max.Y : Local.Min.Y, Index & 4 ? Local.Max.Z : Local.Min.Z)));
		}
		return Result;
	};
	const TArray<FVector, TInlineAllocator<8>> CornersA = Corners(FrameA, LocalA);
	const TArray<FVector, TInlineAllocator<8>> CornersB = Corners(FrameB, LocalB);
	const FVector AxesA[3] = {FrameA.GetUnitAxis(EAxis::X), FrameA.GetUnitAxis(EAxis::Y), FrameA.GetUnitAxis(EAxis::Z)};
	const FVector AxesB[3] = {FrameB.GetUnitAxis(EAxis::X), FrameB.GetUnitAxis(EAxis::Y), FrameB.GetUnitAxis(EAxis::Z)};
	TArray<FVector, TInlineAllocator<15>> Axes(AxesA, 3);
	Axes.Append(AxesB, 3);
	for (const FVector& AxisA : AxesA)
	{
		for (const FVector& AxisB : AxesB)
		{
			const FVector Cross = FVector::CrossProduct(AxisA, AxisB);
			if (Cross.SizeSquared() > UE_KINDA_SMALL_NUMBER)
			{
				Axes.Add(Cross.GetUnsafeNormal());
			}
		}
	}
	for (const FVector& Axis : Axes)
	{
		double MinimumA = UE_BIG_NUMBER;
		double MaximumA = -UE_BIG_NUMBER;
		double MinimumB = UE_BIG_NUMBER;
		double MaximumB = -UE_BIG_NUMBER;
		for (const FVector& Corner : CornersA)
		{
			MinimumA = FMath::Min(MinimumA, Corner | Axis);
			MaximumA = FMath::Max(MaximumA, Corner | Axis);
		}
		for (const FVector& Corner : CornersB)
		{
			MinimumB = FMath::Min(MinimumB, Corner | Axis);
			MaximumB = FMath::Max(MaximumB, Corner | Axis);
		}
		if (FMath::Min(MaximumA, MaximumB) - FMath::Max(MinimumA, MinimumB) <= MinimumDepth)
		{
			return false;
		}
	}
	return true;
}

void FAcEnvCellRoomOverlap::Record(uint32 CellId, const FAcEnvCell& Cell, const AActor* Shell, const FTransform* AbsoluteFrame)
{
	bool bSeenOutside = false;
	const UStaticMeshComponent* Mesh = Shell ? Cast<UStaticMeshComponent>(Shell->GetRootComponent()) : nullptr;
	if (Mesh && Mesh->GetStaticMesh() && AbsoluteFrame && Cell.TryGetSeenOutside(bSeenOutside) && bSeenOutside)
	{
		Record(CellId, *AbsoluteFrame, Mesh->GetStaticMesh()->GetBoundingBox());
	}
}

void FAcEnvCellRoomOverlap::Record(uint32 CellId, const FTransform& AbsoluteFrame, const FBox& LocalBounds)
{
	Rooms.Add(CellId, FRoom{AbsoluteFrame, LocalBounds});
}

TArray<uint32> FAcEnvCellRoomOverlap::FindOverlapping(const TSet<uint32>& Interior, const TArray<uint32>& Candidates) const
{
	TArray<const FRoom*> InteriorRooms;
	for (const uint32 Cell : Interior)
	{
		if (const FRoom* Room = Rooms.Find(Cell))
		{
			InteriorRooms.Add(Room);
		}
	}
	TArray<uint32> Result;
	for (const uint32 Candidate : Candidates)
	{
		const FRoom* Room = Interior.Contains(Candidate) ? nullptr : Rooms.Find(Candidate);
		if (Room && InteriorRooms.ContainsByPredicate([Room](const FRoom* Own)
		{
			return RoomsInterpenetrate(Own->AbsoluteFrame, Own->LocalBounds, Room->AbsoluteFrame, Room->LocalBounds, MinimumDepthCm);
		}))
		{
			Result.Add(Candidate);
		}
	}
	return Result;
}

void FAcEnvCellRoomOverlap::Prune(uint32 PlayerCell, const FAcEnvCell* Cell, TSet<uint32>& InOutDesired,
	TSet<uint32>& InOutPortalRequired) const
{
	TSet<uint32> Interior = {PlayerCell};
	if (Cell)
	{
		for (const int32 Visible : Cell->Visible)
		{
			Interior.Add((PlayerCell & 0xFFFF0000u) | (static_cast<uint32>(Visible) & 0xFFFFu));
		}
	}
	for (const uint32 Foreign : FindOverlapping(Interior, InOutDesired.Array()))
	{
		InOutDesired.Remove(Foreign);
		InOutPortalRequired.Remove(Foreign);
	}
}
