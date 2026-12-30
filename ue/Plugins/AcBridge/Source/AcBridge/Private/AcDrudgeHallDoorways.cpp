// AcDrudgeHall: the doorways in the hall walls and the torches mounted beside and between them.
#include "AcDrudgeHall.h"
#include "AcDrudgeHallInternal.h"

#include "AcDungeonFrame.h"
#include "AcEnvCellPatch.h"
#include "Algo/AnyOf.h"
#include "AcWallTorchComponent.h"
#include "AcWorldStreamerTypes.h"
#include "Math/Box2D.h"
#include "Math/Transform.h"


/** Where a convex outline crosses the line Coordinate[Axis] = At: the span of its other coordinate. */
static bool CrossOutline(const TArray<FVector2D>& Outline, int32 Axis, double At, FVector2D& OutSpan)
{
	OutSpan = FVector2D(TNumericLimits<double>::Max(), TNumericLimits<double>::Lowest());
	int32 Crossings = 0;
	for (int32 Index = 0; Index < Outline.Num(); ++Index)
	{
		const FVector2D& A = Outline[Index];
		const FVector2D& B = Outline[(Index + 1) % Outline.Num()];
		if ((A[Axis] - At) * (B[Axis] - At) < 0.0)
		{
			const double Other = FMath::Lerp(A[1 - Axis], B[1 - Axis], (At - A[Axis]) / (B[Axis] - A[Axis]));
			OutSpan.X = FMath::Min(OutSpan.X, Other);
			OutSpan.Y = FMath::Max(OutSpan.Y, Other);
			++Crossings;
		}
	}
	return Crossings >= 2;
}

int32 AcDrudgeHall::ThresholdFacing(const FAcEnvCell& Mouth, int32 MouthSide, const FAcEnvCellPortal& Opening, const FAcEnvCell& Hall)
{
	const int32 Quarter = AcDrudgeHallPrivate::QuarterTurn(Mouth);
	const uint32 Floors = FloorSlots(Hall);
	if (!Opening.bHasBounds || Quarter == INDEX_NONE || Floors == 0 ||
		!FMath::IsNearlyEqual(Mouth.AcPos.X, FMath::GridSnap(Mouth.AcPos.X, 10.0), .002) ||
		!FMath::IsNearlyEqual(Mouth.AcPos.Y, FMath::GridSnap(Mouth.AcPos.Y, 10.0), .002))
	{
		return INDEX_NONE;
	}
	const FVector Outward = FQuat(FVector::UpVector, FMath::DegreesToRadians(90.0 * MouthSide)).RotateVector(FVector::YAxisVector);
	FVector Foot = (Opening.Min + Opening.Max) * .5;
	Foot.Z = Opening.Min.Z;
	if (!FMath::IsNearlyEqual(FVector::DotProduct(Foot, Outward), 5.0, .002))
	{
		return INDEX_NONE;
	}
	// Step just into the hall, at both jambs and the centre. An opening above this floor
	// (or beside a cutout) must not acquire a sill bedded on paving that is elsewhere.
	const FVector Along(Outward.Y, -Outward.X, 0);
	for (const double Offset : {-1.64, 0., 1.64})
	{
		const FVector World = Mouth.AcPos + Mouth.AcRot.RotateVector(Foot + Outward * .01 + Along * Offset);
		const FVector Local = Hall.AcRot.UnrotateVector(World - Hall.AcPos);
		if (!Hall.Patches.ContainsByPredicate([&](const FAcEnvCellPatch& Patch)
		{
			if (Patch.Slot >= 32 || !(Floors & (1u << Patch.Slot)) ||
				FMath::Abs(FVector::DotProduct(Patch.Normal, Local) - Patch.Distance) > .003)
			{
				return false;
			}
			const FVector U = AcEnvCellPatch::Along(Patch.Normal);
			const FVector V = FVector::CrossProduct(Patch.Normal, U);
			FVector2D Span = FVector2D::ZeroVector;
			const double Y = FVector::DotProduct(Local, V);
			return CrossOutline(Patch.Outline, 0, FVector::DotProduct(Local, U) + .000001, Span) &&
				Y >= Span.X - .00001 && Y <= Span.Y + .00001;
		}))
		{
			return INDEX_NONE;
		}
	}
	return (Quarter + MouthSide) % 4;
}

/** The doorways of the surround's size in the cell's masked hall walls. A wall with a doorway is
 *  several patches of one plane: where two of them stand apart on the wall's foot and a third closes
 *  the gap overhead, level, there is a doorway. The upper hall's are the same opening on the upper
 *  wall's foot, six metres up: from the hall's floor they are its windows, onto the storey beside it. */
TArray<AcDrudgeHallPrivate::FHallDoorway> AcDrudgeHallPrivate::FindDoorways(const FAcEnvCell& Cell, uint32 Mask)
{
	TArray<FHallDoorway> Result;
	TArray<bool> bGrouped;
	bGrouped.SetNumZeroed(Cell.Patches.Num());
	for (int32 First = 0; First < Cell.Patches.Num(); ++First)
	{
		const FAcEnvCellPatch& Plane = Cell.Patches[First];
		if (bGrouped[First] || Plane.Slot >= 32 || !(Mask & (1u << Plane.Slot)) || !IsHallWall(Cell, Plane))
		{
			continue;
		}
		TArray<int32, TInlineAllocator<8>> Group;
		double Foot = TNumericLimits<double>::Max();
		for (int32 Index = First; Index < Cell.Patches.Num(); ++Index)
		{
			const FAcEnvCellPatch& Patch = Cell.Patches[Index];
			if (!bGrouped[Index] && Patch.Slot == Plane.Slot && FVector::DotProduct(Patch.Normal, Plane.Normal) > .9999 &&
				FMath::Abs(Patch.Distance - Plane.Distance) < .001)
			{
				bGrouped[Index] = true;
				Group.Add(Index);
				for (const FVector2D& Point : Patch.Outline)
				{
					Foot = FMath::Min(Foot, Point.Y);
				}
			}
		}
		// The stretches of wall standing on its foot, in order along it.
		TArray<FVector2D, TInlineAllocator<8>> Standing;
		for (const int32 Index : Group)
		{
			FVector2D Span;
			if (CrossOutline(Cell.Patches[Index].Outline, 1, Foot + .05, Span))
			{
				Standing.Add(Span);
			}
		}
		Standing.Sort([](const FVector2D& A, const FVector2D& B) { return A.X < B.X; });
		for (int32 Index = 0; Index + 1 < Standing.Num(); ++Index)
		{
			const double Left = Standing[Index].Y;
			const double Right = Standing[Index + 1].X;
			if (FMath::Abs(Right - Left - DoorwayWidth) > DoorwayTolerance)
			{
				continue;
			}
			// The wall over the opening begins at one height from side to side.
			bool bLevel = true;
			for (const double Along : {Left + .05, (Left + Right) / 2.0, Right - .05})
			{
				double Head = TNumericLimits<double>::Max();
				for (const int32 Other : Group)
				{
					FVector2D Span;
					if (CrossOutline(Cell.Patches[Other].Outline, 0, Along, Span))
					{
						Head = FMath::Min(Head, Span.X);
					}
				}
				bLevel = bLevel && FMath::Abs(Head - Foot - DoorwayHeight) <= DoorwayTolerance;
			}
			if (bLevel)
			{
				Result.Add({Group[0], (Left + Right) / 2.0, Foot, Cell.Surfaces[Plane.Slot] == AcDrudgeHallPrivate::UpperHallWall});
			}
		}
	}
	return Result;
}

bool AcDrudgeHall::HasFloorDoorwayAt(const FAcEnvCell& Cell, const FVector& Foot)
{
	const FVector Local = Cell.AcRot.UnrotateVector(Foot - Cell.AcPos);
	for (const AcDrudgeHallPrivate::FHallDoorway& Doorway : AcDrudgeHallPrivate::FindDoorways(Cell, StyledSlots(Cell)))
	{
		const FAcEnvCellPatch& Plane = Cell.Patches[Doorway.Patch];
		const FVector Along = AcEnvCellPatch::Along(Plane.Normal);
		const FVector Sill = Plane.Distance * Plane.Normal + Doorway.Middle * Along +
			Doorway.Sill * FVector::CrossProduct(Plane.Normal, Along);
		if (!Doorway.bRaised && Local.Equals(Sill, AcDrudgeHallPrivate::DoorwayTolerance)) { return true; }
	}
	return false;
}

/** Highest walkable patch below an AC placement. The vertical projection must land inside
 * the patch, so a gallery elsewhere in the cell cannot lend its height to the torch. */
static TOptional<double> FloorUnderTorch(const FAcEnvCell& Cell, const FVector& World)
{
	const FVector Point = Cell.AcRot.UnrotateVector(World - Cell.AcPos);
	TOptional<double> Floor;
	for (const FAcEnvCellPatch& Patch : Cell.Patches)
	{
		if (Patch.Normal.Z < .7)
		{
			continue;
		}
		const double Z = (Patch.Distance - Patch.Normal.X * Point.X - Patch.Normal.Y * Point.Y) / Patch.Normal.Z;
		if (Z > Point.Z || (Floor.IsSet() && Z <= Floor.GetValue()))
		{
			continue;
		}
		const FVector Projected(Point.X, Point.Y, Z);
		const FVector Along = AcEnvCellPatch::Along(Patch.Normal);
		const double Across = FVector::DotProduct(Projected, FVector::CrossProduct(Patch.Normal, Along));
		FVector2D Span{FVector2D::ZeroVector};
		if (CrossOutline(Patch.Outline, 0, FVector::DotProduct(Projected, Along) + .000001, Span) &&
			Across >= Span.X - .001 && Across <= Span.Y + .001)
		{
			Floor = Z;
		}
	}
	return Floor.IsSet() ? TOptional<double>(Cell.AcPos.Z + Floor.GetValue()) : TOptional<double>();
}

/** Follow at most two full-width bay joins on this walking level. A narrow door,
 * a horizontal opening into the next storey, or a change of floor stops the search. */
static void GatherTorchBays(const FAcEnvCell& Cell, double Floor, TFunctionRef<const FAcEnvCell*(uint16)> FindCell,
	TArray<const FAcEnvCell*, TInlineAllocator<16>>& OutBays)
{
	OutBays.Add(&Cell);
	int32 First = 0;
	for (int32 Step = 0; Step < 2; ++Step)
	{
		const int32 End = OutBays.Num();
		for (int32 Index = First; Index < End; ++Index)
		{
			const FAcEnvCell& Bay = *OutBays[Index];
			for (const FAcEnvCellPortal& Portal : Bay.Portals)
			{
				const FVector Extent = Portal.Max - Portal.Min;
				if (!Portal.bHasBounds || Portal.OtherCell == 0xFFFF || Extent.Size2D() < 9.9 || Extent.Z < 2.0 ||
					!FMath::IsNearlyEqual(Bay.AcPos.Z + Portal.Min.Z, Floor, .25))
				{
					continue;
				}
				const FAcEnvCell* Other = FindCell(Portal.OtherCell);
				if (Other && Other->Surfaces.Contains(AcDrudgeHallPrivate::LowerHallFloor) && AcDrudgeHallPrivate::QuarterTurn(*Other) != INDEX_NONE)
				{
					OutBays.AddUnique(Other);
				}
			}
		}
		First = End;
	}
}

/** Return the cell-local mounting elevation, or no mount when retail already covers it. */
static TOptional<double> LocalTorchRow(const FAcEnvCell& Cell, const FVector& LocalMount, const FVector& LocalNormal,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell, const AcDrudgeHall::FTorchRule& Rule)
{
	const FVector World = Cell.AcPos + Cell.AcRot.RotateVector(LocalMount);
	const FVector Facing = Cell.AcRot.RotateVector(LocalNormal);
	const TOptional<double> Floor = FloorUnderTorch(Cell, World);
	if (!Floor.IsSet())
	{
		return LocalMount.Z;
	}
	TArray<const FAcEnvCell*, TInlineAllocator<16>> Bays;
	GatherTorchBays(Cell, Floor.GetValue(), FindCell, Bays);
	struct FReference
	{
		double Distance;
		double Height;
		bool bSameWall;
	};
	TArray<FReference, TInlineAllocator<8>> References;
	for (const FAcEnvCell* Bay : Bays)
	{
		for (const FAcScenePlacement& Torch : Bay->Statics)
		{
			const double Distance = FVector::Dist2D(Torch.AcPos, World);
			if (Distance > Rule.RowSearch || !UAcWallTorchComponent::IsWallTorchSetup(Torch.ModelId))
			{
				continue;
			}
			const TOptional<double> Below = FloorUnderTorch(*Bay, Torch.AcPos);
			if (!Below.IsSet() || !FMath::IsNearlyEqual(Below.GetValue(), Floor.GetValue(), .25))
			{
				continue;
			}
			if (Distance < Rule.RowCovers)
			{
				return {};
			}
			const bool bSameWall = FMath::Abs(FVector::DotProduct(Torch.AcPos - World, Facing)) < .45 &&
				FVector::DotProduct(Torch.AcRot.RotateVector(-FVector::YAxisVector), Facing) > .95;
			References.Add({Distance, Torch.AcPos.Z - Below.GetValue(), bSameWall});
		}
	}
	double Height = Rule.Height;
	if (!References.IsEmpty())
	{
		References.Sort([](const FReference& A, const FReference& B)
		{
			if (A.bSameWall != B.bSameWall) { return A.bSameWall; }
			if (A.Distance != B.Distance) { return A.Distance < B.Distance; }
			return A.Height < B.Height;
		});
		const FReference& Nearest = References[0];
		// Two equally local rows at different heights provide no clear reference.
		if (!References.ContainsByPredicate([&](const FReference& Other)
		{
			return Other.bSameWall == Nearest.bSameWall && Other.Distance <= Nearest.Distance + 1.0 &&
				FMath::Abs(Other.Height - Nearest.Height) > .25;
		}))
		{
			Height = Nearest.Height;
		}
	}
	return Floor.GetValue() - Cell.AcPos.Z + Height;
}

/** Where a torch goes on one of the cell's walls: the middle of the first that stands whole there. OutMore, when given,
 *  takes the middles of the cell's other whole walls too. */
static bool WholeWallMount(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell, const AcDrudgeHall::FTorchRule& Rule,
	bool bMatchRetailRow, FTransform& OutMount, TArray<FTransform>* OutMore = nullptr, bool bSingleWall = false, uint32 WallSurface = AcDrudgeHallPrivate::LowerHallWall)
{
	bool bFound = false;
	const FIntPoint Place = AcDrudgeHallPrivate::GridPlace(Cell);
	if (AcDrudgeHallPrivate::QuarterTurn(Cell) == INDEX_NONE)
	{
		return false;
	}
	const FQuat Turn = Cell.AcRot.GetNormalized();
	// The way each side's wall looks (into the room): west, east, south, north; and the order they are tried in.
	const FVector Looks[] = {FVector(1, 0, 0), FVector(-1, 0, 0), FVector(0, 1, 0), FVector(0, -1, 0)};
	const int32 EvenOrder[] = {0, 1, 2, 3};
	const int32 OddOrder[] = {3, 2, 1, 0};
	const int32* Order = (Place.X & 1) ? OddOrder : EvenOrder;
	for (const int32 Side : MakeArrayView(Order, bSingleWall ? 1 : 4))
	{
		// The side's wall: every patch of the chosen wall finish on one plane looking that way.
		const FAcEnvCellPatch* Plane = nullptr;
		FVector2D Along(TNumericLimits<double>::Max(), TNumericLimits<double>::Lowest());
		double Foot = TNumericLimits<double>::Max();
		for (const FAcEnvCellPatch& Patch : Cell.Patches)
		{
			if (!AcDrudgeHallPrivate::IsHallWall(Cell, Patch) || Cell.Surfaces[Patch.Slot] != WallSurface ||
				(!bSingleWall && FVector::DotProduct(Turn.RotateVector(Patch.Normal), Looks[Side]) < .999) ||
				(Plane && FMath::Abs(Patch.Distance - Plane->Distance) > .001))
			{
				continue;
			}
			Plane = Plane ? Plane : &Patch;
			for (const FVector2D& Point : Patch.Outline)
			{
				Along.X = FMath::Min(Along.X, Point.X);
				Along.Y = FMath::Max(Along.Y, Point.X);
				Foot = FMath::Min(Foot, Point.Y);
			}
		}
		if (!Plane)
		{
			continue;
		}
		// Whole at the torch's height for its clearance to either side of the wall's middle.
		const double Middle = (Along.X + Along.Y) / 2.0;
		const FVector Run = AcEnvCellPatch::Along(Plane->Normal);
		FVector Point = Plane->Normal * (Plane->Distance + Rule.StandOff) + Run * Middle + FVector(0, 0, Foot + Rule.Height);
		if (bMatchRetailRow)
		{
			const TOptional<double> Z = LocalTorchRow(Cell, Point, Plane->Normal, FindCell, Rule);
			if (!Z.IsSet()) { continue; }
			Point.Z = Z.GetValue();
		}
		TArray<FVector2D, TInlineAllocator<8>> Spans;
		for (const FAcEnvCellPatch& Patch : Cell.Patches)
		{
			FVector2D Span;
			if (Patch.Slot == Plane->Slot && FVector::DotProduct(Patch.Normal, Plane->Normal) > .9999 &&
				FMath::Abs(Patch.Distance - Plane->Distance) <= .001 && CrossOutline(Patch.Outline, 1, Point.Z, Span))
			{
				Spans.Add(Span);
			}
		}
		Spans.Sort([](const FVector2D& A, const FVector2D& B) { return A.X < B.X; });
		double Reached = Middle - Rule.Clearance;
		for (const FVector2D& Span : Spans)
		{
			if (Span.X <= Reached + .01)
			{
				Reached = FMath::Max(Reached, Span.Y);
			}
		}
		if (Reached < Middle + Rule.Clearance)
		{
			continue;
		}
		// The cell's (x, y, z) is the mesh's (x, -y, z); the torch looks along its own +Y.
		const double Facing = FMath::RadiansToDegrees(FMath::Atan2(-Plane->Normal.Y, Plane->Normal.X));
		const FTransform Mount(FRotator(0.0, Facing - 90.0, 0.0), FVector(Point.X, -Point.Y, Point.Z) * 100.0);
		if (bFound)
		{
			OutMore->Add(Mount);
			continue;
		}
		OutMount = Mount;
		bFound = true;
		if (!OutMore)
		{
			return true;
		}
	}
	return bFound;
}

bool AcDrudgeHall::TorchMount(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell, const FTorchRule& Rule,
	FTransform& OutMount, TArray<FTransform>* OutMore)
{
	if (IsRaisedHallBridge(Cell, FindCell)) { return WholeWallMount(Cell, FindCell, Rule, true, OutMount, nullptr, false, AcDrudgeHallPrivate::UpperHallWall); }
	if (IsDiagonalTorchBay(Cell, FindCell))
	{
		return WholeWallMount(Cell, FindCell, Rule, true, OutMount, nullptr, /*bSingleWall*/ true);
	}
	if (!Cell.Surfaces.Contains(AcDrudgeHallPrivate::LowerHallFloor) || !WholeWallMount(Cell, FindCell, Rule, true, OutMount))
	{
		return false;
	}
	const FIntPoint Place = AcDrudgeHallPrivate::GridPlace(Cell);
	if (Rule.Spacing <= 1 || ((Place.X + Place.Y) & 1))
	{
		return true;
	}
	const FVector Steps[] = {FVector(-10, 0, 0), FVector(10, 0, 0), FVector(0, -10, 0), FVector(0, 10, 0)};
	// The spacing leaves an even cell's stretch to its neighbours: one with no neighbour on its level that could light a wall
	// (a landing over open bays, the Underground City's 0x01E902A5) lights its own.
	if (!Algo::AnyOf(Steps, [&](const FVector& Step)
	{
		const FAcEnvCell* Neighbour = FloorNeighbour(Cell, Step, FindCell);
		FTransform Unused{FTransform::Identity};
		return Neighbour && WholeWallMount(*Neighbour, FindCell, Rule, false, Unused);
	}))
	{
		// Alone on its level, it lights each of its whole walls: one torch leaves the far side of the room black.
		if (OutMore)
		{
			FTransform First{FTransform::Identity};
			WholeWallMount(Cell, FindCell, Rule, true, First, OutMore);
		}
		return true;
	}
	// Nor does a neighbour on its level light a torch near this one's wall (a retail torch covers the neighbour's, or the
	// neighbour's stands on a far wall): the gap is the even cell's to light (the Underground City's 0x01E901CC). Along one
	// wall the spacing puts the neighbour's torch ten metres off.
	auto InBlock = [](const FAcEnvCell& Owner, const FTransform& Mount)
	{
		const FVector Local = Mount.GetLocation() / 100.0;
		return Owner.AcPos + Owner.AcRot.GetNormalized().RotateVector(FVector(Local.X, -Local.Y, Local.Z));
	};
	const FVector Own = InBlock(Cell, OutMount);
	if (!Algo::AnyOf(Steps, [&](const FVector& Step)
	{
		const FAcEnvCell* Neighbour = FloorNeighbour(Cell, Step, FindCell);
		FTransform Theirs{FTransform::Identity};
		return Neighbour && WholeWallMount(*Neighbour, FindCell, Rule, true, Theirs) && FVector::Dist(InBlock(*Neighbour, Theirs), Own) < 10.5;
	}))
	{
		return true;
	}
	if (!Rule.bHandOff)
	{
		return false;
	}
	// An even cell lights only a torch handed on: by a neighbour at the hall's edge (it has a wall) that has
	// no whole wall, whose first neighbour with one, west, east, south, north, is this cell.
	for (const FVector& Step : Steps)
	{
		const FAcEnvCell* Giver = FloorNeighbour(Cell, Step, FindCell);
		FTransform Unused{FTransform::Identity};
		if (!Giver || !Giver->Surfaces.Contains(AcDrudgeHallPrivate::LowerHallWall) || WholeWallMount(*Giver, FindCell, Rule, false, Unused))
		{
			continue;
		}
		for (const FVector& From : Steps)
		{
			const FAcEnvCell* Heir = FloorNeighbour(*Giver, From, FindCell);
			if (Heir && WholeWallMount(*Heir, FindCell, Rule, false, Unused))
			{
				if (Heir->AcPos.Equals(Cell.AcPos, .05))
				{
					return true;
				}
				break;
			}
		}
	}
	return false;
}

void AcDrudgeHall::DoorwayTorchMounts(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell, const FTorchRule& Rule,
	TArray<FTransform>& OutMounts, bool bBridgeDeck)
{
	if (Rule.DoorwayFlank <= 0.0 || (!bBridgeDeck && !Cell.Surfaces.Contains(AcDrudgeHallPrivate::LowerHallFloor)) || AcDrudgeHallPrivate::QuarterTurn(Cell) == INDEX_NONE)
	{
		return;
	}
	// The hall torches standing by: this cell's and its neighbours' on its level, the rule's and retail's (a rule torch
	// stands down for a retail one), in the landblock's frame. A doorway one of them already lights takes none.
	auto InBlock = [](const FAcEnvCell& Owner, const FVector& Mount)
	{
		return Owner.AcPos + Owner.AcRot.GetNormalized().RotateVector(FVector(Mount.X, -Mount.Y, Mount.Z) / 100.0);
	};
	TArray<FVector, TInlineAllocator<12>> Torches;
	auto Gather = [&](const FAcEnvCell& Other)
	{
		FTransform Mount{FTransform::Identity};
		TArray<FTransform> More;
		if (TorchMount(Other, FindCell, Rule, Mount, &More))
		{
			Torches.Add(InBlock(Other, Mount.GetLocation()));
			for (const FTransform& Extra : More) { Torches.Add(InBlock(Other, Extra.GetLocation())); }
		}
		for (const FAcScenePlacement& Static : Other.Statics)
		{
			if (UAcWallTorchComponent::IsWallTorchSetup(Static.ModelId)) { Torches.Add(Static.AcPos); }
		}
	};
	Gather(Cell);
	for (const FVector& Step : {FVector(-10, 0, 0), FVector(10, 0, 0), FVector(0, -10, 0), FVector(0, 10, 0)})
	{
		if (const FAcEnvCell* Neighbour = FloorNeighbour(Cell, Step, FindCell)) { Gather(*Neighbour); }
	}
	for (const AcDrudgeHallPrivate::FHallDoorway& Doorway : AcDrudgeHallPrivate::FindDoorways(Cell, StyledSlots(Cell)))
	{
		const FAcEnvCellPatch& Plane = Cell.Patches[Doorway.Patch];
		if (Doorway.bRaised != bBridgeDeck || Cell.Surfaces[Plane.Slot] != (bBridgeDeck ? AcDrudgeHallPrivate::UpperHallWall : AcDrudgeHallPrivate::LowerHallWall))
		{
			continue;
		}
		const FVector Run = AcEnvCellPatch::Along(Plane.Normal);
		const FVector Up = FVector::CrossProduct(Plane.Normal, Run);
		const FVector Head = Cell.AcPos + Cell.AcRot.GetNormalized().RotateVector(Plane.Normal * Plane.Distance + Run * Doorway.Middle +
			Up * (Doorway.Sill + Rule.Height));
		if (Torches.ContainsByPredicate([&Head](const FVector& Torch) { return FVector::Dist(Torch, Head) < 6.0; }))
		{
			continue;
		}
		// One torch, on whichever side of the doorway that stands lies farther from the nearest torch already lighting the hall.
		TOptional<FTransform> Best;
		double BestGap = -1.0;
		for (const double Side : {-1.0, 1.0})
		{
			const double Along = Doorway.Middle + Side * Rule.DoorwayFlank;
			FVector Point = Plane.Normal * (Plane.Distance + Rule.StandOff) + Run * Along + Up * (Doorway.Sill + Rule.Height);
			const TOptional<double> Z = LocalTorchRow(Cell, Point, Plane.Normal, FindCell, Rule);
			if (!Z.IsSet())
			{
				continue;
			}
			Point.Z = Z.GetValue();
			// The wall stands at the torch's height for a hand's breadth to either side of it.
			const FVector2D AtFace(FVector::DotProduct(Point, Run), FVector::DotProduct(Point, Up));
			bool bStanding = false;
			for (const FAcEnvCellPatch& Patch : Cell.Patches)
			{
				FVector2D Span;
				bStanding |= Patch.Slot == Plane.Slot && FVector::DotProduct(Patch.Normal, Plane.Normal) > .9999 &&
					FMath::Abs(Patch.Distance - Plane.Distance) <= .001 && CrossOutline(Patch.Outline, 1, AtFace.Y, Span) &&
					Span.X <= AtFace.X - .3 && Span.Y >= AtFace.X + .3;
			}
			if (!bStanding)
			{
				continue;
			}
			const FVector Block = Cell.AcPos + Cell.AcRot.GetNormalized().RotateVector(Point);
			double Gap = TNumericLimits<double>::Max();
			for (const FVector& Torch : Torches) { Gap = FMath::Min(Gap, FVector::Dist(Torch, Block)); }
			if (Gap > BestGap)
			{
				const double Facing = FMath::RadiansToDegrees(FMath::Atan2(-Plane.Normal.Y, Plane.Normal.X));
				Best = FTransform(FRotator(0.0, Facing - 90.0, 0.0), FVector(Point.X, -Point.Y, Point.Z) * 100.0);
				BestGap = Gap;
			}
		}
		if (Best)
		{
			OutMounts.Add(*Best);
			Torches.Add(Cell.AcPos + Cell.AcRot.GetNormalized().RotateVector(
				FVector(Best->GetLocation().X, -Best->GetLocation().Y, Best->GetLocation().Z) / 100.0));
		}
	}
}

int32 AcDrudgeHall::DoorwayCount(const FAcEnvCell& Cell, uint32 Mask)
{
	return AcDrudgeHallPrivate::FindDoorways(Cell, Mask).Num();
}

bool AcDrudgeHallPrivate::IsDoorwayLintelBlocked(const FAcEnvCell& Cell, const FHallDoorway& Doorway)
{
	const FAcEnvCellPatch& Plane = Cell.Patches[Doorway.Patch];
	const FVector Along = AcEnvCellPatch::Along(Plane.Normal);
	const FVector Up = FVector::CrossProduct(Plane.Normal, Along);
	const FVector Middle = Plane.Distance * Plane.Normal + Doorway.Middle * Along + Doorway.Sill * Up;
	const double HeadZ = Middle.Z + DoorwayHeight * Up.Z;
	return AcDungeonFrame::DoorwayLintelDepth(Cell, Middle, Along, Plane.Normal,
		DoorwayWidth * 0.5 + DoorwayLintelBearing, HeadZ, DoorwayLintelProud) < DoorwayLintelProud - 0.01;
}

uint32 AcDrudgeHall::BlockedDoorwayMask(const FAcEnvCell& Cell, uint32 Mask)
{
	if (Cell.Statics.IsEmpty())
	{
		return 0u;
	}
	uint32 Blocked = 0u;
	const TArray<AcDrudgeHallPrivate::FHallDoorway> Doorways = AcDrudgeHallPrivate::FindDoorways(Cell, Mask);
	for (int32 Index = 0; Index < Doorways.Num() && Index < 32; ++Index)
	{
		if (AcDrudgeHallPrivate::IsDoorwayLintelBlocked(Cell, Doorways[Index]))
		{
			Blocked |= (1u << Index);
		}
	}
	return Blocked;
}
