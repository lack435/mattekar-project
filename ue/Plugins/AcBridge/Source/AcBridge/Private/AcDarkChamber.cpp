#include "AcDarkChamber.h"

#include "AcDungeonGeneration.h"
#include "AcEnvCellPatch.h"
#include "AcEnvCellProfile.h"
#include "AcExcavatedPassageMesh.h"
#include "AcNarrowPassage.h"
#include "Math/Box.h"
#include "ProceduralMeshComponent.h"

using AcDarkChamber::OchreFloor;
using AcDarkChamber::OchreRoof;
using AcDarkChamber::OchreUpperWall;
using AcDarkChamber::OchreWall;

bool AcDarkChamber::IsCenter(const FAcEnvCell& Cell)
{
	return Cell.Portals.Num() == 5 &&
		((Cell.Surfaces.Contains(FloorSurface) && !Cell.Surfaces.Contains(0x0800017Bu)) ||
		(Cell.Surfaces.Contains(OchreFloor) && !Cell.Surfaces.Contains(OchreWall)));
}

// Every bay sharing a grid vertex sees the same incident panels, even
// when a third bay supplies the ceiling over the projecting corner.
static void FindWallCorner(AcDarkChamber::FTile& Tile, TConstArrayView<AcDarkChamber::FPanel> Panels, const FVector& Foot)
{
	using namespace AcDarkChamber;
	const FPanel* First = nullptr;
	const FPanel* Second = nullptr;
	for (const FPanel& Panel : Panels)
	{
		if (!Panel.Height || Panel.Base.Z != Foot.Z) { continue; }
		const FVector ToFoot = Foot - Panel.Base;
		if (ToFoot.GetAbsMax() > 500.01 || FMath::Abs(FVector::DotProduct(ToFoot, Panel.Normal)) > .01) { continue; }
		if (Second) { return; } // A branch or a double-sided partition.
		Second = First;
		First = &Panel;
	}
	if (!Second) { return; }
	const double Cosine = FVector::DotProduct(First->Normal, Second->Normal);
	if (Cosine < -.001 || Cosine > .999) { return; }
	const FVector Bisector = (First->Normal + Second->Normal).GetSafeNormal();
	const double Slope = FVector::DotProduct(Bisector, (First->Base - Foot).GetSafeNormal());
	if (Slope * FVector::DotProduct(Bisector, Second->Base - Foot) <= 0.) { return; }
	// A continuous bend crosses the seam between two storeys. A bend
	// that ends under a landing must die away before reaching its lip.
	const double Top = Foot.Z + First->Height;
	if (!Tile.Corners.IsEmpty())
	{
		FWallCorner& Below = Tile.Corners.Last();
		if (Below.Top == Foot.Z && (Foot - Below.Foot).SizeSquared2D() < .01 &&
			Below.Bisector.Equals(Bisector, .001) && FMath::IsNearlyEqual(Below.Slope, Slope, .001))
		{
			Below.Top = Top;
			return;
		}
	}
	Tile.Corners.Add(FWallCorner{Foot, Bisector, Slope, Top});
}

void AcDarkChamber::FindWallCorners(FTile& Tile, TConstArrayView<FPanel> Panels)
{
	const FVector Center = Tile.Frame.GetTranslation();
	for (double X : {-500., 500.})
	{
		for (double Y : {-500., 500.})
		{
			for (double Z = 0.; Z < Tile.RoofHeight(); Z += 600.)
			{
				FindWallCorner(Tile, Panels, FVector(Center.X + X, Center.Y + Y, Z));
			}
		}
	}
}

// The center defines a common frame for all nine squares and their separate lids.
// Derive the outer walls from the grid and cut a return only for a real opening.
static void MeasureDarkRoom(uint32 CenterId, TFunctionRef<const FAcEnvCell*(uint32)> FindCell,
	TMap<uint32, AcDarkChamber::FTile>& OutTiles)
{
	using namespace AcDarkChamber;
	const FAcEnvCell* Center = FindCell(CenterId);
	if (!Center || !IsCenter(*Center)) { return; }
	const FVector Mirror(1., -1., 1.);
	const FVector Half(5., 5., 0.);
	const FVector Height(0., 0., 6.);
	// The taller variant has another four metres of walls above the lower
	// course and clips all four corners. Validate both storeys together.
	const FAcEnvCellPortal* RoofLink = Center->Portals.FindByPredicate([](const FAcEnvCellPortal& Portal)
	{
		return Portal.bHasBounds && FMath::IsNearlyEqual(Portal.Min.Z, 6., .002);
	});
	if (!RoofLink) { return; }
	const FAcEnvCell* Roof = FindCell((CenterId & 0xffff0000u) | RoofLink->OtherCell);
	const bool bDropped = Center->Surfaces.Contains(OchreFloor);
	const uint32 Ceiling = bDropped ? OchreRoof : 0x0800017Cu;
	if (!Roof || !Roof->Surfaces.Contains(Ceiling) || (bDropped && Roof->Portals.Num() != 1)) { return; }
	const bool bTall = Roof->Portals.Num() == 5;
	const FVector Axes[] = {FVector::XAxisVector, -FVector::XAxisVector, FVector::YAxisVector, -FVector::YAxisVector};
	TMap<FIntVector, uint32> Grid;
	TMap<uint32, FTile> Tiles;
	TArray<FPanel> Walls;
	TArray<FVector> Exits;
	TArray<FIntVector> Pending;
	Grid.Add(FIntVector::ZeroValue, CenterId);
	Pending.Add(FIntVector::ZeroValue);
	while (!Pending.IsEmpty())
	{
		const FIntVector Key = Pending.Pop();
		const uint32 Id = Grid.FindChecked(Key);
		const FAcEnvCell& Cell = *FindCell(Id);
		const FVector Origin(Key.X * 10., Key.Y * 10., Key.Z * 6.);
		const FQuat Turn = Center->AcRot.Inverse() * Cell.AcRot;
		const int32 Quarter = FMath::RoundToInt(Turn.Rotator().Yaw / 90.);
		const FQuat Rotation = FRotator(0., Quarter * 90., 0.).Quaternion();
		if (!Turn.Equals(Rotation, .0001) ||
			!Center->AcRot.UnrotateVector(Cell.AcPos - Center->AcPos).Equals(Origin, .005)) { return; }

		FTile& Tile = Tiles.Add(Id);
		Tile.bTallOctagon = bTall;
		Tile.bDroppedCenter = bDropped;
		Tile.Frame = FTransform(Rotation.Inverse(), Origin * Mirror * 100.);
		TArray<AcEnvCellProfile::FFace> Faces;
		TArray<FBox> Openings;
		const auto Connect = [&](const FBox& Box, const FIntVector& Step)
		{
			Openings.Add(Box);
			const FAcEnvCellPortal* Link = Cell.Portals.FindByPredicate([&](const FAcEnvCellPortal& Portal)
			{
				return Portal.bHasBounds && Box.Min.Equals(Portal.Min, .002) && Box.Max.Equals(Portal.Max, .002);
			});
			if (!Link) { return false; }
			const uint32 Next = (Id & 0xffff0000u) | Link->OtherCell;
			const FIntVector Target = Key + Step;
			if (const uint32* Known = Grid.Find(Target)) { return *Known == Next; }
			if (!FindCell(Next) || Grid.FindKey(Next)) { return false; }
			Grid.Add(Target, Next);
			Pending.Add(Target);
			return true;
		};
		const bool bCorner = bTall && Key.X && Key.Y;
		const bool bUpperRing = bDropped && Key.Z && (Key.X || Key.Y);
		const FVector Rise = Key.Z ? FVector(0., 0., bTall || bUpperRing ? 4. : 0.) : Height;
		const double Area = bCorner ? 50. : 100.;
		if (Key.Z)
		{
			Faces.Add({Ceiling, -FVector::UpVector, -Rise.Z, Area});
			if (!Connect(FBox(-Half, Half), FIntVector(0, 0, -1))) { return; }
		}
		else
		{
			Faces.Add({bDropped ? OchreFloor : FloorSurface, FVector::UpVector, 0., Area});
			if (!Connect(FBox(Height - Half, Height + Half), FIntVector(0, 0, 1))) { return; }
		}
		if (Rise.Z > 0.)
		{
			const uint32 Wall = bDropped ? (Key.Z ? OchreUpperWall : OchreWall) : (Key.Z ? 0x0800018Au : 0x0800017Bu);
			if (bCorner)
			{
				const FVector Diagonal(-Key.X, -Key.Y, 0.);
				Walls.Add(FPanel{Tile.Frame.GetTranslation(), Diagonal.GetSafeNormal() * Mirror, Rise.Z * 100.});
				Faces.Add({Wall, Rotation.UnrotateVector(Diagonal.GetSafeNormal()), 0., 10. * Diagonal.Size() * Rise.Z});
			}
			for (const FVector& Axis : Axes)
			{
				const FVector Direction = Rotation.RotateVector(Axis);
				const FIntVector Step(FMath::RoundToInt(Direction.X), FMath::RoundToInt(Direction.Y), 0);
				const FVector Side = Axis * 5.;
				const FVector Span = Half - Side.GetAbs();
				// Around the low centre the upper ring faces solid rock on
				// both sides. Only the two lateral neighbours share portals.
				const bool bInnerWall = bUpperRing && Key.X + Step.X == 0 && Key.Y + Step.Y == 0;
				if (!bInnerWall && FMath::Abs(Key.X + Step.X) <= 1 && FMath::Abs(Key.Y + Step.Y) <= 1)
				{
					if (!Connect(FBox(Side - Span, Side + Span + Rise), Step)) { return; }
					continue;
				}
				if (bCorner) { continue; }
				const FVector Outward = FVector(Step.X, Step.Y, 0.) * Mirror;
				Walls.Add(FPanel{Tile.Frame.GetTranslation() + Outward * 500., -Outward, Rise.Z * 100.});
				const FBox Door(Side - Span / 3., Side + Span / 3. + Height * .5);
				const bool bDoor = !Key.Z && Cell.Portals.ContainsByPredicate([&](const FAcEnvCellPortal& Portal)
				{
					return Door.Min.Equals(Portal.Min, .002) && Door.Max.Equals(Portal.Max, .002);
				});
				Faces.Add({Wall, -Axis, -5., 10. * Rise.Z - (bDoor ? 10. : 0.)});
				if (bDoor)
				{
					Openings.Add(Door);
					Tile.OpenSides |= Step.X ? 1 : 2;
					if (bDropped) { Exits.Add((Origin + 5. * Direction) * Mirror * 100.); }
				}
			}
		}
		// Bounds describe the drawn patches only. A centre tile is a single horizontal face.
		const FVector Plane = Key.Z ? Rise : FVector::ZeroVector;
		const FBox PatchBounds = Faces.Num() == 1 ? FBox(Plane - Half, Plane + Half) : FBox(-Half, Half + Rise);
		if (Cell.Portals.Num() != Openings.Num() || !AcEnvCellProfile::Matches(Cell, Faces, PatchBounds, Openings)) { return; }
	}
	if (Tiles.Num() != 18) { return; }
	for (TPair<uint32, FTile>& Pair : Tiles)
	{
		FindWallCorners(Pair.Value, Walls);
		if (bDropped && Pair.Value.Frame.GetTranslation().Z == 0.) { Pair.Value.Exits = Exits; }
	}
	OutTiles.Append(MoveTemp(Tiles));
}

// A partial match must never take over the centre or an unlit tile of
// a fitted gallery. Check the seed even when starting from its far lid.
bool AcDarkChamber::HasFittedChamber(TConstArrayView<uint16> Members, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	const auto Lookup = [&FindCell](uint32 Id) { return FindCell(static_cast<uint16>(Id)); };
	TMap<uint32, FTile> Tiles;
	for (const uint16 Id : Members)
	{
		const FAcEnvCell& Part = *FindCell(Id);
		if (IsCenter(Part)) { MeasureDarkRoom(Id, Lookup, Tiles); }
		if (IsBridgeDeck(Part)) { MeasureRavine(Id, Lookup, Tiles); }
		if (IsMineSeed(Part)) { MeasureMine(Id, Lookup, Tiles); }
		if (IsGallerySeed(Part) || IsLowEntrance(Part)) { MeasureGallery(Id, Lookup, Tiles); }
		if (!Tiles.IsEmpty()) { return true; }
	}
	return false;
}

void AcDarkChamber::Measure(const AcDungeonGeneration::FBlockSnapshot& Block, uint32 CenterId, TMap<uint32, FTile>& OutTiles)
{
	MeasureDarkRoom(CenterId, [&Block](uint32 Id) { return Block.Find(Id); }, OutTiles);
}

static const FAcEnvCell* DarkPocketNeighbor(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell,
	bool& bOutCeiling)
{
	bOutCeiling = ((Cell.Portals.Num() == 1 || Cell.Portals.Num() == 5) && Cell.Surfaces.Contains(0x0800017Cu)) ||
		(Cell.Portals.Num() == 1 && Cell.Surfaces.Contains(OchreRoof));
	// Descend from the upper ring before tracing the full-height links.
	// At a corner the path to the centre also crosses a side bay.
	const FAcEnvCell* Floor = &Cell;
	if (Cell.Portals.Num() == 3 && Cell.Surfaces.Contains(OchreUpperWall) && Cell.Surfaces.Contains(OchreRoof))
	{
		const FAcEnvCellPortal* Below = Cell.Portals.FindByPredicate([](const FAcEnvCellPortal& Link)
		{
			return Link.bHasBounds && FMath::IsNearlyZero(Link.Max.Z, .002);
		});
		Floor = Below ? FindCell(Below->OtherCell) : nullptr;
	}
	else if (bOutCeiling)
	{
		// A tall middle lid has four horizontal links as well as the drop.
		if (Cell.Portals.Num() == 5) { return &Cell; }
		Floor = FindCell(Cell.Portals[0].OtherCell);
	}
	if (!Floor) { return nullptr; }
	if (bOutCeiling && AcDarkChamber::IsCenter(*Floor)) { return &Cell; }
	const bool bOchre = Floor->Surfaces.Contains(OchreFloor);
	const uint32 Wall = bOchre ? OchreWall : 0x0800017Bu;
	if (!Floor->Surfaces.Contains(Wall) || (!bOchre && !Floor->Surfaces.Contains(AcDarkChamber::FloorSurface))) { return nullptr; }
	// A low corner has two full-height links towards the centre. Ignore
	// half-height exits even when they happen to lead to the same finish.
	const FAcEnvCell* Side = nullptr;
	for (const FAcEnvCellPortal& Link : Floor->Portals)
	{
		if (!Link.bHasBounds || !FMath::IsNearlyEqual(Link.Max.Z - Link.Min.Z, 6., .002)) { continue; }
		const FAcEnvCell* Next = FindCell(Link.OtherCell);
		if (Next && AcDarkChamber::IsCenter(*Next)) { return bOutCeiling ? nullptr : Floor; }
		if (Next && Next->Surfaces.Contains(Wall)) { Side = Next; }
	}
	return Side;
}

// In a low room one closed corner gets the overhead vein. The others use the
// solid return, leaving the ceiling clear between the larger pools.
static bool HasCornerVeinAbove(const AcDarkChamber::FTile& Tile, int32 Turn)
{
	return !Tile.bDroppedCenter && !Tile.OpenSides && Tile.Frame.GetTranslation().Equals(
		FRotator(0., -90. * Turn, 0.).RotateVector(FVector(-1000., -1000., 0.)), .01);
}

static bool FitCornerWallVein(const AcDarkChamber::FTile& Tile, int32 Turn, FTransform& OutMount)
{
	const FVector Side = Tile.Frame.GetTranslation();
	if (Tile.bTallOctagon)
	{
		// The chamfer runs through the tile origin. Stagger its veins along
		// the cut and up the lower course, below the separate upper mesh.
		const int32 Corner = Side.X > 0. ? (Side.Y > 0. ? 0 : 3) : (Side.Y > 0. ? 1 : 2);
		const int32 Phase = (Corner + Turn) & 3;
		constexpr double Offsets[] = {-104., 66., 205., -187.};
		constexpr double Heights[] = {367., 218., 451., 273.};
		const FVector Inward = Tile.Frame.InverseTransformVectorNoScale(-Side).GetSafeNormal();
		const FVector Along = FVector::CrossProduct(Inward, FVector::UpVector);
		const FVector Seat = Along * Offsets[Phase] + FVector::UpVector * Heights[Phase];
		OutMount = FTransform(Along.Rotation(), Seat, FVector(1.2, 1., 1.));
		return true;
	}
	if (Tile.OpenSides == 3 || HasCornerVeinAbove(Tile, Turn)) { return false; }
	const bool bDoor = Tile.OpenSides != 0;
	const bool bUseX = bDoor ? Tile.OpenSides == 2 : (Side.X * Side.Y > 0.) != ((Turn & 1) != 0);
	const FVector Outward = bUseX ? FVector(FMath::Sign(Side.X), 0., 0.) : FVector(0., FMath::Sign(Side.Y), 0.);
	const FVector TowardCorner = Side / 1000. - Outward;
	const FVector Offset = Outward * 500. + TowardCorner * (bDoor ? 121. : 61.) + FVector::UpVector * (bDoor ? 215. : 327.);
	const FVector Inward = Tile.Frame.InverseTransformVectorNoScale(-Outward);
	const FVector Along = FVector::CrossProduct(Inward, FVector::UpVector);
	OutMount = FTransform(Along.Rotation(), Tile.Frame.InverseTransformVectorNoScale(Offset), FVector(1.2, 1., 1.));
	return true;
}

static FVector DarkRelief(const FVector& P, const AcDarkChamber::FTile& Tile, TConstArrayView<FTransform> Openings, double& OutRib);

// Give the turn of a landing a warm seam. Above a drop, a cooler
// seam can rake the walkway beside it where there is no roof light.
static bool FitLandingVein(const AcDarkChamber::FTile& Tile, bool bRaisedFloor, int32 Phase, FTransform& OutMount)
{
	using namespace AcDarkChamber;
	if (bRaisedFloor ? Tile.Exits.Num() > 2 : Phase % 3 == 2) { return false; }
	const FVector Base = Tile.Frame.GetTranslation();
	const FPanel* Bank = nullptr;
	FVector Offset = FVector::ZeroVector;
	for (const FPanel& Panel : Tile.Panels)
	{
		if (!Panel.Height || !(Panel.Base + Panel.Normal * 500.).Equals(Base, .01)) { continue; }
		const FVector Along = FVector::CrossProduct(Panel.Normal, FVector::UpVector);
		// Prefer the face continuing along the landing over a short
		// return hidden from the approach. Look one bay either way.
		for (const double Sign : {-1., 1.})
		{
			const FVector Step = Along * (Sign * 1000.);
			if (bRaisedFloor && !Tile.Exits.Contains(Base + Step * .5)) { continue; }
			const bool bContinues = Tile.Panels.ContainsByPredicate([&](const FPanel& Other)
			{
				if (bRaisedFloor)
				{
					return !Other.bDoor && Other.Normal == Panel.Normal && Other.Base.Equals(Panel.Base + Step, .01);
				}
				return !Other.Height && Other.Base.Equals(Base + Step, .01);
			});
			if (!bContinues && (!bRaisedFloor || Bank)) { continue; }
			Bank = &Panel;
			Offset = Step * (bRaisedFloor ? .12 : .28);
		}
	}
	if (!Bank) { return false; }
	const FVector Along = FVector::CrossProduct(Bank->Normal, FVector::UpVector);
	const FVector Point = Bank->Base + Offset + FVector::UpVector * (bRaisedFloor ? 243. : 178.);
	double Rib = 0.;
	const FVector Seat = Tile.Frame.InverseTransformPosition(Point + DarkRelief(Point, Tile, {}, Rib));
	const FVector Strike = Tile.Frame.InverseTransformVectorNoScale(Along);
	OutMount = FTransform(Strike.Rotation(), Seat, FVector(bRaisedFloor ? 1.67 : 1.41, 1., 1.));
	return true;
}

// Light the turns of the upper walk. Below, a blind end folds back
// on itself within two bays. Pick one corner of each such pair.
static bool HasLowerWallLight(const AcDarkChamber::FTile& Tile, const AcDarkChamber::FPanel& Bank)
{
	const FVector Base = Tile.Frame.GetTranslation();
	const bool bCorner = Tile.Exits.Num() == 2;
	for (const AcDarkChamber::FPanel& Other : Tile.Panels)
	{
		if (!Other.Height) { continue; }
		// Light both flanks of a projecting pedestal just behind its outer turn.
		if (!bCorner && !Other.bDoor && FVector::DotProduct(Other.Normal, Bank.Normal) == 0. &&
			Other.Base.Equals(Bank.Base + (Other.Normal - Bank.Normal) * 500., .01)) { return true; }
		// Rake the lower exit from the opposite face, clear of its opening.
		if (Other.bDoor && Other.Normal == -Bank.Normal &&
			Other.Base.Equals(Bank.Base + Bank.Normal * 2000., .01)) { return true; }
		if (bCorner && (Other.Base - Base).Equals(Other.Normal * -1500., .01) &&
			(FMath::RoundToInt((Base.X + Base.Y) / 1000.) & 1) == 0) { return true; }
	}
	return false;
}

// Keep the lower wall and the landing on separate lighting budgets.
// Count retained lights in the anchor and its vertical neighbour.
static bool FindGalleryPocket(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell,
	FTransform& OutMount, bool& bOutCeiling, TArray<uint16>& OutMembers, AcDarkChamber::FChamberSurvey* Survey)
{
	using namespace AcDarkChamber;
	const bool bRoof = Cell.Surfaces.Contains(OchreRoof);
	const bool bFloor = Cell.Surfaces.Contains(OchreFloor);
	if (!bRoof && !bFloor && !IsGallerySeed(Cell)) { return false; }
	const FAcEnvCellPortal* Link = Cell.Portals.FindByPredicate([&](const FAcEnvCellPortal& Portal)
	{
		if (!Portal.bHasBounds || !FMath::IsNearlyEqual(Portal.Min.Z, Portal.Max.Z, .002)) { return false; }
		const FAcEnvCell* Other = FindCell(Portal.OtherCell);
		if (Cell.ShapeKey == 0x005B0000) { return Other && Other->ShapeKey == 0x00640000; }
		return Other && (IsGallerySeed(*Other) || (!bRoof && Other->Surfaces.Contains(OchreRoof)) ||
			(bRoof && Cell.ShapeKey == 0x00CA0000 && IsLowEntrance(*Other)) ||
			(bRoof && (Cell.ShapeKey == 0x00D90000 || Cell.ShapeKey == 0x00950000) && Other->Surfaces.Contains(OchreFloor)));
	});
	if (!Link) { return false; }
	const FAcEnvCell* Neighbor = FindCell(Link->OtherCell);
	if (!Neighbor) { return false; }
	const FAcEnvCellPortal* Return = Neighbor->Portals.FindByPredicate([&](const FAcEnvCellPortal& Portal)
	{
		return FindCell(Portal.OtherCell) == &Cell;
	});
	if (!Return) { return false; }
	const uint16 Anchor = Return->OtherCell;
	const bool bLanding = Neighbor->Surfaces.Contains(OchreRoof);
	const bool bRimRoof = bRoof && Neighbor->Surfaces.Contains(OchreFloor);
	const bool bUpperDoor = Neighbor->ShapeKey == 0x005B0000;
	const bool bMiddle = Cell.ShapeKey == 0x00640000 && bUpperDoor;
	uint16 Seed = bLanding || bMiddle ? Anchor : Link->OtherCell;
	if (bRoof && bUpperDoor)
	{
		// A shaft's lid looks down through the upper doorway to the same seed as the wall light.
		const FAcEnvCellPortal* Back = Neighbor->Portals.FindByPredicate([&](const FAcEnvCellPortal& Portal)
		{
			const FAcEnvCell* Below = FindCell(Portal.OtherCell);
			return Below && Below->ShapeKey == 0x00640000;
		});
		if (!Back) { return false; }
		Seed = Back->OtherCell;
	}
	FChamberSurvey Local;
	if (const FTile* Measured = (Survey ? *Survey : Local).FindGalleryLight(Anchor, Seed,
		[&](uint32 Id) { return FindCell(static_cast<uint16>(Id)); }))
	{
		const FTile& Tile = *Measured;
		const bool bDeep = Tile.Gallery == EGallery::Deep;
		const bool bEntranceLid = bRimRoof && Tile.Gallery == EGallery::Low && IsLowEntrance(*Neighbor);
		if (bRimRoof && !bDeep && !bEntranceLid) { return false; }
		// Seat the upper corner vein on the same course as the bare marker it replaces.
		const bool bCornerBank = bDeep && bRimRoof && Cell.ShapeKey == 0x00950000;
		const FVector Base = Tile.Frame.GetTranslation();
		const int32 Phase = FMath::RoundToInt((Base.X + 2. * Base.Y) / 1000.);
		const FPanel* Bank = nullptr;
		int32 Doors = 0;
		for (const FPanel& Panel : Tile.Panels)
		{
			if (!Panel.Height || !(Panel.Base + Panel.Normal * 500.).Equals(Base, .01)) { continue; }
			if (Panel.bDoor) { ++Doors; }
			else if (!Bank) { Bank = &Panel; }
		}
		const bool bShaft = Tile.Gallery == EGallery::Shaft;
		if (bShaft && !bRoof)
		{
			// A lamp on the far landing cannot reach the other end of
			// the jump. Give each doorway a low seam on its solid bank,
			// subordinate to any retained torch on that landing.
			const bool bDoorBank = bFloor || Cell.ShapeKey == 0x005B0000;
			if ((!bMiddle && !bDoorBank) || !Bank) { return false; }
			const FVector Along = FVector::CrossProduct(Bank->Normal, FVector::UpVector);
			const FVector Point = Bank->Base + Along * (bDoorBank ? -91. : 116.) +
				FVector::UpVector * (bDoorBank ? 187. : 347.);
			double Rib = 0.;
			const FVector Seat = Tile.Frame.InverseTransformPosition(Point + DarkRelief(Point, Tile, {}, Rib));
			OutMount = FTransform(Tile.Frame.InverseTransformVectorNoScale(Along).Rotation(), Seat, FVector(1.55, 1., 1.));
			bOutCeiling = false;
			OutMembers.Add(Anchor);
			return true;
		}
		if (bDeep && (!bRoof || bCornerBank))
		{
			if (!Bank || Doors || (!bCornerBank && (!bFloor || (!bLanding && !HasLowerWallLight(Tile, *Bank))))) { return false; }
			const FVector Along = FVector::CrossProduct(Bank->Normal, FVector::UpVector);
			const double Height = bCornerBank ? 96. : bLanding ? 258. : Tile.Exits.Num() == 2 ? 214. : 364.;
			const FVector Point = Bank->Base + Along * ((Phase & 1) ? -119. : 87.) + FVector::UpVector * Height;
			double Rib = 0.;
			const FVector Seat = Tile.Frame.InverseTransformPosition(Point + DarkRelief(Point, Tile, {}, Rib));
			OutMount = FTransform(Tile.Frame.InverseTransformVectorNoScale(Along).Rotation(), Seat, FVector(1.67, 1., 1.));
		}
		else if (bRoof)
		{
			if (!bEntranceLid && !bDeep && !bShaft && !Doors && Phase % 3 != 2) { return false; }
			const FVector Point(Base.X + 93., Base.Y - 76., Tile.RoofHeight());
			double Rib = 0.;
			const FVector Seat = Tile.Frame.InverseTransformPosition(Point + DarkRelief(Point, Tile, {}, Rib));
			OutMount = FTransform(FRotator(0., 37. + Phase * 49., 90.), Seat, FVector(2.6, 1., 1.));
		}
		else if (bLanding)
		{
			if (Doors || !Bank || !FitLandingVein(Tile, bFloor, Phase, OutMount)) { return false; }
		}
		else if (Bank)
		{
			const FVector Along = FVector::CrossProduct(Bank->Normal, FVector::UpVector);
			const FVector Point = Bank->Base + Along * ((Phase & 1) ? 132. : -97.) +
				FVector::UpVector * (236. + 43. * (Phase % 4));
			const FVector Strike = Tile.Frame.InverseTransformVectorNoScale(Along);
			OutMount = FTransform(Strike.Rotation(), Tile.Frame.InverseTransformPosition(Point),
				FVector(Doors ? 1.55 : 1.87, 1., 1.));
		}
		else if (Doors >= 2)
		{
			// Two opposite doors leave no bank. Set the seam into the
			// floor alongside the lane, out of the way of both gates.
			const FVector Across = Tile.Frame.InverseTransformVectorNoScale(
				FVector::CrossProduct(Tile.Exits[0] - Base, FVector::UpVector).GetSafeNormal());
			OutMount = FTransform(FRotator(0., Across.Rotation().Yaw + 90., -90.), Across * 283.);
		}
		else { return false; }
		bOutCeiling = bRoof && !bCornerBank;
		OutMembers.Add(Anchor);
		// The shaft lid is a separate cell six metres above the jump.
		// A lamp in the approach below doesn't light the cap.
		if (!bShaft) { OutMembers.Add(Link->OtherCell); }
		return true;
	}
	return false;
}

static constexpr uint32 WideStraight = 0x01940000u;
static constexpr uint32 WideJunctionCenter = 0x01950002u;

void AcDarkChamber::CenterWidePassageCharts(TMap<uint32, FTile>& Tiles)
{
	// Half-precision mesh UVs at 128 m step by 12.5 cm, enough to collapse
	// adjacent samples. Keep a shared origin across the block's turns and
	// straights. Relief and light mounts stay in the original frame.
	FBox Bounds(ForceInit);
	for (const TPair<uint32, FTile>& Pair : Tiles)
	{
		if (Pair.Value.IsWidePassage()) { Bounds += Pair.Value.Frame.GetTranslation(); }
	}
	if (!Bounds.IsValid)
	{
		for (const TPair<uint32, FTile>& Pair : Tiles)
		{
			if (Pair.Value.UsesPassageChart()) { Bounds += Pair.Value.PassageChart.GetTranslation(); }
		}
		if (!Bounds.IsValid) { return; }
	}
	const FVector Center = Bounds.GetCenter();
	for (TPair<uint32, FTile>& Pair : Tiles)
	{
		if (Pair.Value.UsesPassageChart())
		{
			Pair.Value.PassageChart.AddToTranslation(-Center);
		}
	}
}

bool AcDarkChamber::IsWidePassageCandidate(const FAcEnvCell& Cell)
{
	// Both shells also carry other palettes. A single mouth polygon can
	// link to two cells on the far side, so count arms at the center.
	if (Cell.Surfaces.Num() < 3) { return false; }
	if (Cell.ShapeKey == WideStraight)
	{
		return Cell.Portals.Num() == 2 && Cell.Surfaces[0] == 0x0800017Cu &&
			Cell.Surfaces[1] == FloorSurface && Cell.Surfaces[2] == 0x0800017Du;
	}
	return (Cell.ShapeKey & 0xFFFFFFFCu) == 0x01950000u && Cell.Surfaces[0] == FloorSurface &&
		Cell.Surfaces[1] == 0x0800017Du && Cell.Surfaces[2] == 0x0800017Cu;
}

static const FAcEnvCell* WidePassageRoot(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	using namespace AcDarkChamber;
	if (!IsWidePassageCandidate(Cell)) { return nullptr; }
	if (Cell.ShapeKey == WideStraight) { return &Cell; }

	// All four siblings must agree before any of them or the straight
	// leading in can carry relief through this opening.
	const FAcEnvCell* Center = &Cell;
	if (Cell.ShapeKey != WideJunctionCenter)
	{
		Center = nullptr;
		for (const FAcEnvCellPortal& Portal : Cell.Portals)
		{
			const FAcEnvCell* Other = FindCell(Portal.OtherCell);
			if (Other && Other->ShapeKey == WideJunctionCenter && Other->AcPos.Equals(Cell.AcPos, .002))
			{
				Center = Other;
				break;
			}
		}
	}
	if (!Center || !IsWidePassageCandidate(*Center) || Center->Portals.Num() != 3) { return nullptr; }
	uint32 Parts = 1u << 2;
	bool bMember = Center == &Cell;
	for (const FAcEnvCellPortal& Portal : Center->Portals)
	{
		const FAcEnvCell* Arm = FindCell(Portal.OtherCell);
		if (!Arm || Arm->ShapeKey == WideStraight || !IsWidePassageCandidate(*Arm) ||
			!Center->AcPos.Equals(Arm->AcPos, .002) || !Center->AcRot.Equals(Arm->AcRot, .001) ||
			!Arm->Portals.ContainsByPredicate([&](const FAcEnvCellPortal& Back) { return FindCell(Back.OtherCell) == Center; }))
		{
			return nullptr;
		}
		Parts |= 1u << (Arm->ShapeKey & 3u);
		bMember |= Arm == &Cell;
	}
	return bMember && Parts == 15u ? Center : nullptr;
}

bool AcDarkChamber::MeasureWidePassage(const FAcEnvCell& Cell,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell, FTile& OutTile)
{
	const FAcEnvCell* Root = WidePassageRoot(Cell, FindCell);
	if (!Root) { return false; }
	const bool bJunction = Root->ShapeKey == WideJunctionCenter;
	OutTile = FTile();
	OutTile.Gallery = bJunction ? EGallery::WideJunction : EGallery::WidePassage;
	OutTile.Frame = FTransform(FRotator(0., -Root->AcRot.Rotator().Yaw, 0.),
		FVector(Root->AcPos.X * 100., -Root->AcPos.Y * 100., 0.));
	const auto JoinEnds = [&](const FAcEnvCell& Piece)
	{
		for (const FAcEnvCellPortal& Portal : Piece.Portals)
		{
			const FAcEnvCell* Next = FindCell(Portal.OtherCell);
			if (!Next || Next == Root || !WidePassageRoot(*Next, FindCell)) { continue; }
			const FVector Step = Root->AcRot.UnrotateVector(Next->AcPos - Root->AcPos);
			if (Step.Equals(FVector(0., 10., 0.), .002)) { OutTile.OpenSides |= 1; }
			if (Step.Equals(FVector(0., -10., 0.), .002)) { OutTile.OpenSides |= 2; }
			if (Step.Equals(FVector(10., 0., 0.), .002)) { OutTile.OpenSides |= 4; }
			if (Step.Equals(FVector(-10., 0., 0.), .002)) { OutTile.OpenSides |= 8; }
		}
	};
	if (bJunction)
	{
		for (const FAcEnvCellPortal& Portal : Root->Portals) { JoinEnds(*FindCell(Portal.OtherCell)); }
	}
	else { JoinEnds(Cell); }
	return true;
}

FVector AcDarkChamber::FTile::LocalSeat(const FVector& Point) const
{
	double Rib = 0.;
	return Frame.InverseTransformPosition(Point + DarkRelief(Point, *this, {}, Rib));
}

bool AcDarkChamber::FindPocket(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell,
	FTransform& OutMount, bool& bOutCeiling, TArray<uint16>& OutMembers, FChamberSurvey* Survey, bool* bOutVisibleLightsOnly)
{
	if (bOutVisibleLightsOnly) { *bOutVisibleLightsOnly = false; }
	FTile Passage;
	if (MeasureWidePassage(Cell, FindCell, Passage))
	{
		// Vary the seat along the run. The original banks lean in one metre
		// over their five-metre rise. Follow the same relief as the render mesh.
		const double Phase = Cell.AcPos.X * .327 + Cell.AcPos.Y * .493 + Cell.AcPos.Z * .13;
		if (Passage.Gallery == EGallery::WideJunction)
		{
			// One honey seam on the closed bank, visible from the stem.
			// Retained lights on any arm count toward the same minimum.
			if (Cell.ShapeKey != WideJunctionCenter) { return false; }
			for (const FAcEnvCellPortal& Portal : Cell.Portals) { OutMembers.Add(Portal.OtherCell); }
			bOutCeiling = false;
			const double Rise = 244. + 37. * FMath::Sin(Phase);
			const FVector Point(77. * FMath::Cos(Phase), -300. + .2 * Rise, Rise);
			double Rib = 0.;
			const FVector Relief = DarkRelief(Passage.Frame.TransformPosition(Point), Passage, {}, Rib);
			OutMount = FTransform(FRotator::ZeroRotator, Point + Passage.Frame.InverseTransformVectorNoScale(Relief),
				FVector(1.72, 1., 1.));
			return true;
		}
		bOutCeiling = FMath::Cos(Phase * .71) > .53;
		const double Side = FMath::Sin(Phase) > 0. ? 1. : -1.;
		const double Height = bOutCeiling ? 500. : 244. + 46. * FMath::Sin(Phase * .57);
		const double Across = bOutCeiling ? 56. * Side : Side * (300. - .2 * Height);
		const FVector Point(Across, 93. * FMath::Cos(Phase), Height);
		double Rib = 0.;
		const FVector Relief = DarkRelief(Passage.Frame.TransformPosition(Point), Passage, {}, Rib);
		const FRotator Strike = bOutCeiling ? FRotator(0., 45. * Side, 90.) : FRotator(0., 90. * Side, 0.);
		OutMount = FTransform(Strike, Point + Passage.Frame.InverseTransformVectorNoScale(Relief),
			FVector(bOutCeiling ? 2.1 : 1.55, 1., 1.));
		return true;
	}
	if (MeasureShaftHall(Cell, FindCell, Passage))
	{
		// Low seams graze the banks under the two shaft shoulders.
		// Count the retained lights of each end bay for its lid too.
		const FVector Base = Passage.Frame.GetTranslation();
		bOutCeiling = Base.Z > 500.;
		FVector Point(115., -500., 295.);
		double Width = 1.9;
		if (bOutCeiling)
		{
			OutMembers.Add(Cell.Portals[0].OtherCell);
			Point = Base + (Base.X < 0. ? FVector(-74., 113., 0.) : FVector(117., 56., 0.));
			Width = 2.6;
		}
		else if (!IsShaftHallCenter(Cell))
		{
			Point = Base.X < 0. ? FVector(-644., -500., 182.) : FVector(705., -500., 251.);
			Width = Base.X < 0. ? 1.23 : 1.57;
		}
		double Rib = 0.;
		const FVector Seat = Passage.Frame.InverseTransformPosition(Point + DarkRelief(Point, Passage, {}, Rib));
		const FVector Strike = bOutCeiling ? FVector(1., Base.X < 0. ? .61 : -.47, 0.) : FVector::XAxisVector;
		FRotator Turn = Passage.Frame.InverseTransformVectorNoScale(Strike).Rotation();
		if (bOutCeiling) { Turn.Roll = 90.; }
		OutMount = FTransform(Turn, Seat, FVector(Width, 1., 1.));
		return true;
	}
	FChamberSurvey LocalSurvey;
	if ((Survey ? *Survey : LocalSurvey).MeasureBankedRoom(Cell, FindCell, Passage))
	{
		return FitBankedPocket(Cell, Passage, FindCell, OutMount, bOutCeiling, OutMembers);
	}
	if ((Survey ? *Survey : LocalSurvey).MeasureFlatRoom(Cell, FindCell, Passage))
	{
		if (!FitFlatPocket(Cell, Passage, OutMount, bOutCeiling, OutMembers)) { return false; }
		// Interior air in a tall hall never submits a drawing cell. Waiting for
		// it leaves the center dark until the light service's streaming timeout.
		OutMembers.RemoveAll([&FindCell](uint16 Index)
		{
			const FAcEnvCell* Other = FindCell(Index);
			return Other && Other->Portals.Num() == 6 && Other->Patches.IsEmpty() && Other->Statics.IsEmpty();
		});
		return true;
	}
	if ((Survey ? *Survey : LocalSurvey).MeasureConnectedRoom(Cell, FindCell, Passage))
	{
		return FitBankedPocket(Cell, Passage, FindCell, OutMount, bOutCeiling, OutMembers);
	}
	if ((Survey ? *Survey : LocalSurvey).FindRavineLight(Cell, FindCell, OutMount, bOutCeiling, OutMembers))
	{
		// The bare markers at the foot of the ravine light small patches
		// of tread. Keep their pools, but only yield the bank to a fixture.
		if (bOutVisibleLightsOnly) { *bOutVisibleLightsOnly = Cell.Surfaces.Contains(FloorSurface); }
		return true;
	}
	FTile Mine;
	FVector MinePoint = FVector::ZeroVector;
	FVector MineStrike = FVector::ZeroVector;
	if (FindMineSeat(Cell, FindCell, Mine, MinePoint, MineStrike, bOutCeiling, OutMembers, Survey))
	{
		double MineRib = 0.;
		const FVector MineSeat = Mine.Frame.InverseTransformPosition(MinePoint + DarkRelief(MinePoint, Mine, {}, MineRib));
		FRotator MineTurn = MineStrike.Rotation();
		if (bOutCeiling) { MineTurn.Roll = 90.; }
		OutMount = FTransform(MineTurn, MineSeat, FVector(bOutCeiling ? 2. : 1.55, 1., 1.));
		return true;
	}
	if (FindGalleryPocket(Cell, FindCell, OutMount, bOutCeiling, OutMembers, Survey)) { return true; }
	const FAcEnvCell* Neighbor = DarkPocketNeighbor(Cell, FindCell, bOutCeiling);
	if (!Neighbor) { return false; }
	for (const FAcEnvCellPortal& Link : Neighbor->Portals)
	{
		const FAcEnvCell* Center = FindCell(Link.OtherCell);
		if (!Center || !IsCenter(*Center)) { continue; }
		TMap<uint32, FTile> Tiles;
		MeasureDarkRoom(Link.OtherCell, [&FindCell](uint32 Id) { return FindCell(static_cast<uint16>(Id)); }, Tiles);
		for (const TPair<uint32, FTile>& Pair : Tiles)
		{
			if (FindCell(static_cast<uint16>(Pair.Key)) != &Cell) { continue; }
			const FTransform& Frame = Pair.Value.Frame;
			const FVector Side = Frame.GetTranslation();
			const int32 Turn = (Link.OtherCell >> 2) & 3;
			if (Pair.Value.bDroppedCenter && Side.Z > 0. && Side.X != 0. && Side.Y != 0.)
			{
				// The low centre occludes the high outer roof. Stagger a long
				// seam and a smaller one across a single diagonal of the ring.
				const FRotator Rotation(0., -90. * Turn, 0.);
				const FVector Corner = Rotation.UnrotateVector(Side);
				if (Corner.X * Corner.Y < 0.) { return false; }
				const bool bLong = Corner.X < 0.;
				const FVector Offset = bLong ? FVector(-108., 67., 0.) : FVector(-65., 122., 0.);
				FVector Point = Side + Rotation.RotateVector(Offset);
				Point.Z = Pair.Value.RoofHeight();
				const FVector Strike = Rotation.RotateVector(bLong ? FVector(1., -.55, 0.) : FVector(.39, 1., 0.));
				const double Yaw = Frame.InverseTransformVectorNoScale(Strike).Rotation().Yaw;
				bOutCeiling = true;
				OutMount = FTransform(FRotator(0., Yaw, 90.), Pair.Value.LocalSeat(Point),
					FVector(bLong ? 2.65 : 2.2, 1., bLong ? 1.18 : .88));
			}
			else if (Pair.Value.bDroppedCenter && Side.Z > 0.)
			{
				// Seat one seam in the underside and two on opposite exposed
				// faces. Use the actual surface displacement for each mount.
				const FVector Radial = Side.GetSafeNormal2D();
				const FVector Along = FVector::CrossProduct(Radial, FVector::UpVector);
				const FRotator Rotation(0., -90. * Turn, 0.);
				const FVector Strike = bOutCeiling ? Rotation.RotateVector(FVector(1., 1., 0.)) : Along;
				if (!bOutCeiling && FMath::Abs(FVector::DotProduct(Radial, Rotation.Vector())) < .99) { return false; }
				const bool bHigh = FVector::DotProduct(Radial, Rotation.Vector()) > 0.;
				const FVector Point = bOutCeiling ? Rotation.RotateVector(FVector(174., 103., 600.)) :
					Radial * 500. + Along * (bHigh ? 153. : -89.) + FVector::UpVector * (bHigh ? 812. : 725.);
				double Rib = 0.;
				const FVector Seat = Frame.InverseTransformPosition(Point + DarkRelief(Point, Pair.Value, {}, Rib));
				const double Yaw = Frame.InverseTransformVectorNoScale(Strike).Rotation().Yaw;
				OutMount = FTransform(FRotator(0., Yaw, bOutCeiling ? 90. : 0.), Seat, FVector(bOutCeiling ? 2.8 : 1.55, 1., 1.));
			}
			else if (bOutCeiling)
			{
				const bool bCenter = Side.Equals(FVector(0., 0., 600.), .01);
				const FTile* Below = Cell.Portals.Num() == 1 ? Tiles.Find(Cell.Portals[0].OtherCell) : nullptr;
				const bool bPairedExits = Below && Below->OpenSides == 3;
				// Turn the vein with the two openings. Keep it off the bisector
				// so the two jambs catch different amounts of light.
				const FRotator Rotation = bPairedExits
					? FRotator(0., Side.Rotation().Yaw - 135., 0.) : FRotator(0., -90. * Turn, 0.);
				if (!bCenter && !bPairedExits && (!Below || !HasCornerVeinAbove(*Below, Turn))) { return false; }
				const double Rise = Pair.Value.bTallOctagon ? 400. : 0.;
				const FVector Offset = bCenter ? FVector(110., 90., Rise) :
					bPairedExits ? FVector(180., -58., 0.) : FVector(-51., 56., 0.);
				const FVector Point = Side + Rotation.RotateVector(Offset);
				double Rib = 0.;
				const FVector Seat = Frame.InverseTransformPosition(Point + DarkRelief(Point, Pair.Value, {}, Rib));
				const FVector Strike(1., bCenter || bPairedExits ? 1. : -1., 0.);
				const FVector Across = Frame.InverseTransformVectorNoScale(Rotation.RotateVector(Strike));
				const double Width = bCenter ? 2.8 : bPairedExits ? 2.4 : 2.2;
				OutMount = FTransform(FRotator(0., Across.Rotation().Yaw, 90.), Seat, FVector(Width, 1., 1.));
			}
			else if (Side.Z == 0. && Side.X != 0. && Side.Y != 0.)
			{
				if (!FitCornerWallVein(Pair.Value, Turn, OutMount)) { return false; }
			}
			else
			{
				if (Side.Z != 0. || !FMath::IsNearlyEqual(Side.Size2D(), 1000., .01)) { continue; }
				const int32 Face = Side.X > 0. ? 0 : Side.Y > 0. ? 1 : Side.X < 0. ? 2 : 3;
				const int32 Phase = (Face + Turn) & 3;
				const FVector Inward = -Frame.InverseTransformVectorNoScale(Side).GetSafeNormal();
				const FVector Along = FVector::CrossProduct(Inward, FVector::UpVector);
				if (Pair.Value.OpenSides)
				{
					if (!Pair.Value.bTallOctagon) { return false; }
					// Follow the edge of the approach, clear of the opening's
					// 167 cm half-width. Local +Y grows up out of the floor.
					const FVector Across = (Phase & 1) ? -Along : Along;
					const FVector Seat = Across * 245. - Inward * 134.;
					const FVector Strike = Across * .07 - Inward;
					OutMount = FTransform(FRotator(0., Strike.Rotation().Yaw, -90.), Seat);
				}
				else
				{
					constexpr double Offsets[] = {-336., -216., 117., -64.};
					constexpr double Heights[] = {279., 236., 343., 281.};
					constexpr double Widths[] = {1.35, 1.7, 2.2, 1.7};
					const FVector Seat = Along * Offsets[Phase] - Inward * 500. + FVector::UpVector * Heights[Phase];
					OutMount = FTransform(Along.Rotation(), Seat, FVector(Widths[Phase], 1., 1.));
				}
			}
			// In the stepped hall a lamp at a doorway covers its own bay
			// and the returns on that wall. It cannot light the underside
			// of the drop or the far side of the upper ring.
			const FVector Mount = Frame.TransformPosition(OutMount.GetLocation());
			for (const TPair<uint32, FTile>& Member : Tiles)
			{
				if (Pair.Value.bDroppedCenter)
				{
					const FVector Bay = Member.Value.Frame.GetTranslation();
					const bool bSameBay = FVector::DistSquared2D(Side, Bay) < .01;
					const FVector Delta = Side - Bay;
					const bool bAlongWall = Side.Z == 0. && Delta.SizeSquared2D() < FMath::Square(1001.) &&
						FMath::IsNearlyZero(FMath::Abs(Mount.X) > FMath::Abs(Mount.Y) ? Delta.X : Delta.Y, .01);
					if (!bSameBay && !bAlongWall) { continue; }
				}
				OutMembers.Add(static_cast<uint16>(Member.Key));
			}
			return true;
		}
	}
	return false;
}

// All distances in the room frame are centimetres. The opening mask belongs to
// this square only and runs out before either end of the ten-metre wall.
static double PortalDistance(const FVector& P, const AcDarkChamber::FTile& Tile)
{
	const FVector Offset = (P - Tile.Frame.GetTranslation()).GetAbs();
	double Distance = 1000.;
	if (Tile.OpenSides & 1) { Distance = FMath::Max(1500. - FMath::Abs(P.X), Offset.Y - 500. / 3.); }
	if (Tile.OpenSides & 2) { Distance = FMath::Min(Distance, FMath::Max(1500. - FMath::Abs(P.Y), Offset.X - 500. / 3.)); }
	return FMath::Max(Distance, P.Z - 300.);
}

// The low lid and the four inner walls are separate cells. Shape both
// edges from the same room point, including where the upper ring turns.
static FVector OverhangOffset(const FVector& P, double Shelf, double Fracture, double Fold)
{
	// Round the existing undercut through the diagonal instead of
	// adding a second cut to the hanging block.
	const double Gap = FMath::Abs(FMath::Abs(P.X) - FMath::Abs(P.Y));
	const double Radius = FMath::Max(FMath::Abs(P.X), FMath::Abs(P.Y)) +
		20. * FMath::Square(FMath::Max(0., 1. - Gap / 80.));
	const double Foot = FMath::SmoothStep(0., 1., (P.Z - 600.) / 400.);
	const double Edge = FMath::SmoothStep(160., 500., Radius) * (1. - FMath::SmoothStep(500., 1050., Radius));
	const double Corner = P.Size2D() - Radius;
	const double Fault = FMath::PerlinNoise2D(FVector2D((P.X + .42 * P.Z) / 219., (P.Y - .23 * P.Z) / 182.));
	const double Lobe = 42. * Fault + 19. * Fold + 22. * (Fracture - .6);
	const double Flare = FMath::Lerp(-47., 84., Foot) + Lobe - .69 * Corner;
	// Undercut the bottom course and let the top merge into the outer roof.
	const double Band = 29. * FMath::Sin((P.Z + Lobe) / 54.) * FMath::Sin(UE_DOUBLE_PI * Foot);
	// Keep the low face distinct, then taper the extra drop where
	// the top of the overhang already follows the arched roof.
	const double Drop = 35. + 40. * Fault + 25. * Shelf - Edge * (53. + 32. * Fold);
	const double Rise = FMath::Lerp(-Drop, -Edge * (27. + 12. * Fold), Foot);
	return P.GetSafeNormal2D() * (Edge * (Flare + Band)) + FVector::UpVector * Rise;
}

// Sample the same nearby panels on both sides of each cell boundary.
// A landing pins the lip of the rock below it as well as the wall above.
struct FGallerySample
{
	FVector Inward = FVector::ZeroVector;
	double Edge = 1000.;
	double PanelEnd = 1000.;
	double Floor = 1000.;
	double Door = 1000.;
	double Join = 1000.;
	double HeaderScale = 1.;
};

static FGallerySample SampleGallery(const FVector& P, const AcDarkChamber::FTile& Tile)
{
	FGallerySample Sample;
	if (Tile.IsRavine())
	{
		// Both the lower walk and the bridge tread meet fixed collision.
		Sample.Floor = FMath::Min(FMath::Abs(P.Z), FMath::Abs(P.Z - 600.));
	}
	for (const AcDarkChamber::FPanel& Panel : Tile.Panels)
	{
		const FVector D = P - Panel.Base;
		const double Beyond = FMath::Max(FMath::Abs(D.X), FMath::Abs(D.Y)) - 500.;
		if (!Panel.Height)
		{
			Sample.Floor = FMath::Min(Sample.Floor, FMath::Max(Beyond, FMath::Abs(D.Z)));
			continue;
		}
		const double Depth = FMath::Abs(FVector::DotProduct(D, Panel.Normal));
		const double Vertical = FMath::Max(-D.Z, D.Z - Panel.Height);
		const double Edge = FMath::Max3(Depth, Beyond, Vertical);
		Sample.Edge = FMath::Min(Sample.Edge, Edge);
		if (Edge > 300.) { continue; }
		if (Tile.Gallery == AcDarkChamber::EGallery::Low)
		{
			Sample.PanelEnd = FMath::Min(Sample.PanelEnd, FMath::Max(Edge, -Beyond));
		}
		Sample.Inward += Panel.Normal * (1. - FMath::SmoothStep(0., 171., Edge));
		if (Panel.bDoor)
		{
			const double Across = FMath::Abs(Panel.Normal.X) > .5 ? FMath::Abs(D.Y) : FMath::Abs(D.X);
			const bool bTapered = Tile.IsShaftHall() || (Tile.IsFlatRoom() && Panel.DoorHeight > 450.);
			const double Taper = bTapered ? .2 * FMath::Clamp(D.Z, 0., Panel.DoorHeight) : 0.;
			const double Distance = FMath::Max3(Depth, Across - Panel.HalfWidth + Taper, FMath::Max(-D.Z, D.Z - Panel.DoorHeight));
			Sample.Door = FMath::Min(Sample.Door, Distance);
			// A high door can have just one metre of rock above it. Carry
			// the reduced relief across the roof as well as the wall so
			// both faces still meet, including between two adjacent doors.
			if (Tile.Gallery == AcDarkChamber::EGallery::Tiered && Panel.Height - Panel.DoorHeight <= 100.)
			{
				const double Near = 1. - FMath::SmoothStep(60., 240., FMath::Max(Depth, Across - Panel.HalfWidth));
				const double High = FMath::SmoothStep(0., Panel.DoorHeight, D.Z);
				Sample.HeaderScale = FMath::Min(Sample.HeaderScale, 1. - .8 * Near * High);
			}
			// The wall below a high sill must meet the sill, but does not
			// own the opening's tunnel material or projecting lintel.
			if (FMath::IsNearlyEqual(Panel.Base.Z, Tile.Frame.GetTranslation().Z, .01))
			{
				Sample.Join = FMath::Min(Sample.Join, Distance);
			}
		}
	}
	Sample.Inward = Sample.Inward.GetClampedToMaxSize(1.);
	return Sample;
}

// Wide beds on a chamber wall should die out or meet a crossing
// fracture before running the length of the hall. Use one field in
// room space so neighbouring panels also agree on the slope of a cut.
static double ChamberBeds(const FVector& P, double Buckle, double Split)
{
	const double Strike = P.X + P.Y;
	const double Drift = FMath::PerlinNoise2D(FVector2D((P.X - P.Y) / 773., P.Z / 473. + .31));
	const double Run = Strike + .23 * P.Z + 94. * Buckle;
	const double Joint = FMath::PerlinNoise2D(FVector2D(Run / 317. + .73, P.Z / 528.));
	// A fault offsets the bedding on its two sides. The broad slope
	// and the smaller chips follow the offset together.
	const double Slip = FMath::SmoothStep(-.14, .14, Joint);
	const double Height = P.Z + 122. * Drift + 56. * Buckle + 15. * Split + 73. * Slip;
	const double Layer = FMath::PerlinNoise2D(FVector2D(Strike / 641. + .26, Height / 219. + .47));
	const double Break = FMath::PerlinNoise2D(FVector2D(Run / 198., Height / 144. + .82));
	const double Parting = FMath::Abs(Layer + .23 * Break + .09 * Buckle);
	const double Bed = FMath::SmoothStep(.0, .19 + .09 * Drift, Parting);
	const double Crack = 1. - FMath::SmoothStep(.01, .14, FMath::Abs(Joint + .09 * Split));
	const double Cut = Crack * FMath::SmoothStep(-.36, .24, Break - .35 * Layer);
	return FMath::Clamp(.42 + .48 * Bed + .14 * Break + .15 * Drift - .37 * Cut, .12, 1.);
}

// On the lower walls, steep joints die out in broad faces. Oblique
// breaks shift the rock on either side so a cleft can fork or close
// before it reaches the ledge. All distances are in the room frame.
static double ChamberJoints(const FVector& P, double Buckle, double Split)
{
	const double Run = P.X + P.Y;
	const double Lean = FMath::PerlinNoise2D(FVector2D((P.X - P.Y) / 573., P.Z / 487. + .36));
	const double Fault = FMath::PerlinNoise2D(FVector2D(Run / 695. + .27,
		(P.Z - .39 * Run + 41. * Buckle + 12. * Split) / 251. + .63));
	const double Slip = FMath::SmoothStep(-.13, .13, Fault) - .5;
	const double Across = Run + .14 * P.Z + 83. * Lean + 34. * Buckle + 69. * Slip;
	const double Joint = FMath::PerlinNoise2D(FVector2D(Across / 208. + .43, P.Z / 481. + .34));
	const double Chip = FMath::PerlinNoise2D(FVector2D(Across / 93., (P.Z + .31 * Run) / 132.));
	const double Width = .22 + .11 * Lean;
	const double Cleft = 1. - FMath::SmoothStep(.008, Width, FMath::Abs(Joint + .22 * Chip + .06 * Split));
	const double Fracture = 1. - FMath::SmoothStep(.0, .15, FMath::Abs(Fault));
	const double Cut = Cleft * (.58 + .33 * Buckle - .18 * Lean);
	const double Face = .87 + .22 * Chip + .14 * Lean + .16 * Slip;
	return FMath::Clamp(Face - FMath::Max(Cut, .46 * Fracture), .07, 1.);
}

// Carry the same joints and offset beds through the steeper bank kit.
// Turn the grain away from the native diagonal cuts.
double AcDarkChamber::BankGrain(const FVector& Point, double Height)
{
	const FVector Grain(1.025 * Point.X - .355 * Point.Y, .355 * Point.X + 1.025 * Point.Y, Point.Z);
	const double Buckle = FMath::PerlinNoise3D(Grain / 238.);
	const double Split = FMath::PerlinNoise3D(Grain / 76.);
	const double Cap = FMath::SmoothStep(235., 566., Height + 93. * Buckle);
	const double Joint = ChamberJoints(Grain, Buckle, Split);
	const double Bed = ChamberBeds(Grain, Buckle, Split);
	return .12 + .78 * FMath::Lerp(Joint, Bed, Cap);
}

static bool OnWallTurn(const FVector& P, const AcDarkChamber::FTile& Tile, const AcDarkChamber::FWallCorner& Corner)
{
	// The folded mine cap continues its bank above the normal lid.
	return P.Z >= Corner.Foot.Z && (P.Z <= Corner.Top || Tile.IsMine());
}

static double WallTurnWeight(const FVector& P, const AcDarkChamber::FTile& Tile,
	const AcDarkChamber::FWallCorner& Corner, double FootHeight)
{
	double Clearance = FMath::Min(FootHeight, P.Z - Corner.Foot.Z);
	if (Corner.Top < Tile.RoofHeight()) { Clearance = FMath::Min(Clearance, Corner.Top - P.Z); }
	if (Tile.Gallery == AcDarkChamber::EGallery::Shaft)
	{
		Clearance = FMath::Min(Clearance, FMath::Abs(P.Z - 1200.));
	}
	return FMath::SmoothStep(0., 72., Clearance);
}

// Vary the amount of stone lost along the edge. A quadratic profile
// cancels each face's slope at the joint and rejoins it tangentially.
static FVector WallCornerOffset(const FVector& P, const AcDarkChamber::FTile& Tile, double FootHeight)
{
	for (const AcDarkChamber::FWallCorner& Corner : Tile.Corners)
	{
		const double Range = (P - Corner.Foot).SizeSquared2D();
		if (Range > 185. * 185. || !OnWallTurn(P, Tile, Corner)) { continue; }
		if (Tile.bDroppedCenter && Corner.Foot.Z > 0.) { continue; }
		const double Phase = .37 * Corner.Foot.X - .61 * Corner.Foot.Y;
		const double Bed = FMath::PerlinNoise2D(FVector2D(Phase / 217., P.Z / 113.));
		const double Chip = FMath::PerlinNoise2D(FVector2D(Phase / 89., P.Z / 43.));
		const double Wear = FMath::SmoothStep(-.55, .55, Bed + .5 * Chip);
		const double High = FMath::SmoothStep(165., 365., FootHeight);
		const double Cut = Corner.Slope < 0. ? 11. + 12. * Wear + 10. * High : 5. + 6. * Wear + 14. * High;
		const double Width = 2. * Cut / FMath::Abs(Corner.Slope);
		const double Blend = FMath::Max(0., 1. - FMath::Sqrt(Range) / Width);
		return Corner.Bisector * (.5 * Corner.Slope * Width * Blend * Blend * WallTurnWeight(P, Tile, Corner, FootHeight));
	}
	return FVector::ZeroVector;
}

static double WidePassageReturn(const FVector& Local, const AcDarkChamber::FTile& Tile)
{
	if (Tile.Gallery == AcDarkChamber::EGallery::WideJunction)
	{
		// Render-space axes of the through route and the side passage.
		const double Through = FMath::Min((Tile.OpenSides & 4) ? 300. : 500. - Local.X,
			(Tile.OpenSides & 8) ? 300. : 500. + Local.X);
		return FMath::Min(Through, (Tile.OpenSides & 2) ? 300. : 500. - Local.Y);
	}
	// The ends are in render space, so the first portal direction is -Y.
	return FMath::Min((Tile.OpenSides & 1) ? 300. : 500. + Local.Y,
		(Tile.OpenSides & 2) ? 300. : 500. - Local.Y);
}

static FVector WidePassageRelief(const FVector& P, const AcDarkChamber::FTile& Tile, double& OutRib)
{
	const FVector Local = Tile.Frame.InverseTransformPosition(P);
	const double Along = P.X + P.Y;
	const double Fold = FMath::PerlinNoise2D(FVector2D(Along / 220., P.Z / 294.));
	const double Split = FMath::PerlinNoise2D(FVector2D(Along / 59., P.Z / 91.));
	const double Shoulder = FMath::SmoothStep(243., 488., P.Z + 64. * Fold);
	OutRib = FMath::Lerp(ChamberJoints(P, Fold, Split), ChamberBeds(P, Fold, Split), Shoulder);
	const double Weight = FMath::SmoothStep(0., 126., WidePassageReturn(Local, Tile));
	// The junction sweeps along X and opens toward +Y. Blend the arch
	// through the two turns, returning to the straight section at each end.
	const bool bJunction = Tile.Gallery == AcDarkChamber::EGallery::WideJunction;
	const double Across = FMath::Abs(Local.X);
	const double Turn = bJunction ? FMath::SmoothStep(-118., 118., Local.Y - Across) *
		FMath::SmoothStep(0., 150., Local.Y) : 1.;
	const double Radius = FMath::Lerp(FMath::Abs(Local.Y), Across, Turn);
	const double Bank = FMath::SmoothStep(0., 85., P.Z) * FMath::SmoothStep(0., 197., Radius);
	const double Cut = 17. * (OutRib - .65) + 10. * Fold + 4. * Split + 17. * Shoulder;
	const FVector Inward(-FMath::Sign(Local.X) * Turn, -FMath::Sign(Local.Y) * (1. - Turn), 0.);
	// Chip the convex noses back toward the stone. Keep both toes fixed.
	const double Bevel = bJunction ? (1. - FMath::SmoothStep(0., 112., FMath::Abs(Local.Y - Across))) *
		FMath::SmoothStep(85., 211., Local.Y) * (24. + 12. * Shoulder + 9. * Fold) : 0.;
	// Sweep the two shoulders into a shallow arch. Evaluate the same field
	// on the roof and the bank so they meet even at different detail levels.
	const double Crown = FMath::SmoothStep(380., 500., P.Z) *
		(20. - 56. * FMath::Square(Radius / 200.) + 21. * Fold + 12. * (OutRib - .5));
	FVector Offset = Tile.Frame.TransformVectorNoScale((Inward * (Bank * (Cut - Bevel)) + FVector::UpVector * Crown) * Weight);
	if (!Tile.ThinWalls.IsEmpty())
	{
		const double Pin = FMath::SmoothStep(0., 15., P.Z) * FMath::SmoothStep(0., 25., WidePassageReturn(Local, Tile));
		Offset = AcDarkChamber::ApplyThinWalls(P, Tile, Offset, Pin);
	}
	return Offset;
}

static FVector DarkRelief(const FVector& P, const AcDarkChamber::FTile& Tile, TConstArrayView<FTransform> Openings, double& OutRib)
{
	if (Tile.IsWidePassage()) { return WidePassageRelief(P, Tile, OutRib); }
	const double EdgeX = 1500. - FMath::Abs(P.X);
	const double EdgeY = 1500. - FMath::Abs(P.Y);
	double Edge = FMath::Min(EdgeX, EdgeY);
	const double Weight = FMath::SmoothStep(-145., 145., EdgeY - EdgeX);
	FVector Inward(-FMath::Sign(P.X) * Weight, -FMath::Sign(P.Y) * (1. - Weight), 0.);
	if (Tile.bTallOctagon)
	{
		const double Diagonal = (2000. - FMath::Abs(P.X) - FMath::Abs(P.Y)) / FMath::Sqrt(2.);
		const FVector TowardRoom(-FMath::Sign(P.X), -FMath::Sign(P.Y), 0.);
		Inward = FMath::Lerp(Inward, TowardRoom.GetSafeNormal(), FMath::SmoothStep(-95., 95., Edge - Diagonal));
		Edge = FMath::Min(Edge, Diagonal);
	}
	const FGallerySample Gallery = Tile.IsGallery() ? SampleGallery(P, Tile) : FGallerySample{};
	if (Tile.IsGallery())
	{
		Edge = Gallery.Edge;
		Inward = Gallery.Inward;
	}
	// Rotate the whole octagon's grain so both X + Y and X - Y vary
	// along each diagonal. Keep the original strike (1.38 X + .67 Y).
	const FVector Grain = Tile.bTallOctagon || Tile.IsMine() || Tile.IsRavine()
		? FVector(1.025 * P.X - .355 * P.Y, .355 * P.X + 1.025 * P.Y, P.Z)
		: P;
	const double Along = Grain.X + Grain.Y;
	const double Buckle = FMath::PerlinNoise2D(FVector2D(Along / 238., P.Z / 285.));
	const double Split = FMath::PerlinNoise2D(FVector2D(Along / 51., P.Z / 76.));
	const double Fold = FMath::Sin(Along / 265. + P.Z / 440.);
	const double FootHeight = Tile.IsGallery() ? Gallery.Floor : P.Z;
	const double Cap = FMath::SmoothStep(239., 487., FootHeight + 82. * Fold + 126. * Buckle);
	// Lean the lower lobes into the shoulder, breaking the crests at different heights.
	const double Phase = Along + 59. * Fold + 73. * Buckle + 14. * Split +
		(.18 + .17 * FMath::Sin(Along / 307.)) * P.Z + 42. * Cap;
	const double Joint = FMath::Abs(FMath::Sin(Phase * UE_DOUBLE_PI / 157.));
	const double Rib = FMath::Pow(Joint, .61);
	const double Seam = FMath::Abs(FMath::Sin((P.Z + 36. * Fold + 51. * Buckle + 8. * Split) / 61.));
	const double Bed = FMath::SmoothStep(.03, .58, Seam);
	OutRib = FMath::Lerp(.87 * Rib + .13 * Bed, .26 * Rib + .74 * Bed, Cap);
	const double RoofHeight = Tile.RoofHeight();
	// Fade into the roof and leave the hanging rock's own relief intact.
	const double Wall = Tile.bDroppedCenter ? 1. - FMath::SmoothStep(290., 440., Edge) : 1.;
	const double Fade = FMath::Min(210., .21 * RoofHeight);
	const double Exposure = Tile.IsMine() ? 1. : Wall * (1. - FMath::SmoothStep(RoofHeight - Fade, RoofHeight, P.Z));
	if (Cap < 1. && Exposure > 0.)
	{
		OutRib = FMath::Lerp(OutRib, ChamberJoints(Grain, Buckle, Split), .87 * (1. - Cap) * Exposure);
	}
	if (Cap > 0. && Exposure > 0.)
	{
		OutRib = FMath::Lerp(OutRib, ChamberBeds(Grain, Buckle, Split), Cap * (.78 + .19 * Buckle) * Exposure);
	}
	// Cut away the joints at player height. Project only high on the wall.
	const double Clearance = FMath::SmoothStep(207., 410., FootHeight);
	const double FromDoor = Tile.IsGallery() ? Gallery.Door : PortalDistance(P, Tile);
	const double Return = FMath::SmoothStep(.01, 91., FromDoor);
	const double Rock = (OutRib - 1.) * (45. + 19. * Clearance) + 5. + 11. * Buckle + 11. * Split;
	double Relief = Rock + Clearance * (18. + 15. * Fold) + 56. * FMath::SmoothStep(RoofHeight - 162., RoofHeight + 10., P.Z);
	if (Tile.Gallery == AcDarkChamber::EGallery::Low)
	{
		// These bays can share a zero-thickness wall with a shaft. Keep
		// the cuts inside the room where the shaft's end wall meets ours.
		const double Shoulder = 1. - FMath::SmoothStep(64., 158., Gallery.PanelEnd);
		Relief = FMath::Lerp(Relief, FMath::Max(Relief, 2. + 6. * OutRib), Shoulder);
	}
	const bool bJump = Tile.Gallery == AcDarkChamber::EGallery::Shaft;
	if (Tile.IsFlatRoom())
	{
		// Keep adjacent thin partitions intact and leave the walk line clear.
		// On a thin wall, leave the lower clamp open so ApplyThinWalls lifts the
		// raw relief smoothly instead of pushing up a flat -6 cm cut plane.
		double MaxFloor = -1000.;
		const double ThinReach = AcDarkChamber::ThinWallReach(P, Tile, MaxFloor);
		const double Unlock = ThinReach * FMath::SmoothStep(-18., -2., MaxFloor);
		const double Low = FMath::Lerp(-6., -40., Unlock);
		Relief = FMath::Clamp(8. + .65 * Relief, Low, 8. + 30. * Clearance);
	}
	if (bJump)
	{
		// Both courses share thin walls with other rooms. Carve into a
		// shallow shoulder, keeping the jump line and its sills clear.
		const double FreeWall = FMath::SmoothStep(170., 340., FMath::Min(P.Z, FMath::Abs(P.Z - 1200.)));
		Relief = FMath::Clamp(11. + .48 * Relief, 1. + 4. * OutRib, 9. + 26. * FreeWall);
	}
	if (Tile.IsMine() || Tile.IsRavine())
	{
		// The two sides of a mine bank can belong to separate runs.
		// Keep the rock on this side and the walking line clear.
		Relief = FMath::Clamp(10. + .55 * Relief, 1. + 3. * OutRib, 9. + 31. * Clearance);
	}
	const double Depth = FMath::SmoothStep(0., 45., FootHeight) * Return * Relief * Gallery.HeaderScale;
	const double Crown = FMath::SmoothStep(RoofHeight - 190., RoofHeight + 10., P.Z) * Gallery.HeaderScale;
	const double Rim = 1. - FMath::SmoothStep(0., 230., Edge);
	const double Fault = FMath::PerlinNoise2D(FVector2D(P.X / 312., P.Y / 235.));
	const double Shelf = FMath::Abs(FMath::Sin((P.Y - .42 * P.X + 118. * Fault + 14. * Split) / 130.));
	const double Vault = 33. + 27. * Fault + 43. * FMath::SmoothStep(.04, .86, Shelf) + 66. * Rim;
	const bool bLowVault = Tile.IsShaftHall() || Tile.IsFlatRoom();
	// Arch the galleries, ravines and octagons between their shoulders. Keep
	// the broken bedding at full depth where it meets the wall.
	const bool bArch = Tile.IsRavine() || Tile.Gallery == AcDarkChamber::EGallery::Low ||
		Tile.Gallery == AcDarkChamber::EGallery::Tiered ||
		Tile.Gallery == AcDarkChamber::EGallery::Deep ||
		Tile.Gallery == AcDarkChamber::EGallery::None;
	const double Arch = bArch ? (1. - FMath::SmoothStep(.04, .95, Rim)) * (51. + 14. * Fault) : 0.;
	const double RoofDrop = Crown * (Vault - Arch) * (bJump ? .32 : Tile.IsMine() ? .34 : bLowVault ? .23 : 1.);
	FVector Base = Inward * Depth * (1. - FMath::SmoothStep(0., 290., Edge)) - FVector::UpVector * RoofDrop;
	Base += WallCornerOffset(P, Tile, FootHeight);
	if (!Tile.LowerLids.IsEmpty())
	{
		// Measure the whole underside, including any adjoining low bays.
		// The exposed lip and the wall rising from it share this field.
		double Distance = 200.;
		for (const FVector& Lid : Tile.LowerLids)
		{
			const FVector D = P - Lid;
			const double Beyond = FMath::Max(FMath::Abs(D.X), FMath::Abs(D.Y)) - 500.;
			Distance = FMath::Min(Distance, FMath::Max(Beyond, FMath::Abs(D.Z)));
		}
		const double Under = 1. - FMath::SmoothStep(0., 200., Distance);
		Base.Z -= Under * (.34 * Vault - Rim * (39. + 17. * Fold));
		Base -= Inward * (Under * Rim * Return * (21. + 14. * Fault));
	}
	if (Tile.IsShaftHall())
	{
		// Pin the complete 10 m square where the retail shaft starts.
		// Ease the lower wall and both lids back to the same opening.
		const double RimDistance = FMath::Max(FMath::Abs(P.X) - 500., 600. - P.Z);
		Base *= FMath::SmoothStep(.01, 135., RimDistance);
	}
	if (Tile.IsMine() && P.Z > 600.)
	{
		// The raised lids carry four more metres of wall. Ease out
		// the shoulder above the join so the full rise stays visible.
		Base *= 1. - .52 * FMath::SmoothStep(600., 702., P.Z);
	}
	if (Tile.IsGallery())
	{
		Base.Z *= FMath::SmoothStep(0., 153., FromDoor);
		// A broken band immediately under a ledge gives its thin edge
		// some weight. Nothing at or above the tread moves with it.
		const double Below = (Tile.Gallery == AcDarkChamber::EGallery::Deep ? 1200. : 600.) - P.Z;
		if (!bJump && !Tile.IsMine() && !Tile.IsRavine() && Below > 0. && Below < 161.)
		{
			const double Spur = FMath::SmoothStep(-.26, .39, Fault + .48 * Buckle + .26 * Split);
			const double Skirt = FMath::SmoothStep(0., 19. + 21. * Spur, Below) *
				(1. - FMath::SmoothStep(28. + 39. * Spur, 79. + 82. * Spur, Below));
			const double Ledge = 1. - FMath::SmoothStep(0., 84., Gallery.Floor - Below);
			Base += Inward * (Skirt * Ledge * (4. + 39. * Spur) * (.47 + .53 * OutRib) * Return);
		}
	}
	if (Tile.bDroppedCenter && P.Z > 500. && Edge > 440.)
	{
		Base += OverhangOffset(P, Shelf, OutRib, Fold);
	}
	const auto FinishThin = [&](const FVector& Value)
	{
		if (Tile.ThinWalls.IsEmpty()) { return Value; }
		const double Pin = FMath::SmoothStep(0., 15., FootHeight) * FMath::SmoothStep(.01, 25., FromDoor);
		return AcDarkChamber::ApplyThinWalls(P, Tile, Value, Pin);
	};
	// Turn the wall out from the shared tunnel ring. Stagger the exposed
	// flanks with the same fractures as the ribs, including around the foot.
	for (const FTransform& Chart : Openings)
	{
		const FVector Q = Chart.TransformPosition(P);
		const double Run = FMath::Max(FMath::Abs(Q.X) - 500. / 3., Q.Z - 300.);
		if (FMath::Abs(Q.Y) > .01 || Run > 154. || Q.Z < -.01) { continue; }
		const double Cover = 1. - FMath::SmoothStep(30., 154., Run);
		const double Roll = FMath::SmoothStep(.01, 38., Run) * Cover;
		const double Foot = 1. - FMath::SmoothStep(0., 78., Q.Z);
		const double Bank = FMath::SmoothStep(0., 26., Q.Z);
		const double Face = 19. + 17. * Split + 16. * Buckle + 14. * Fold + Foot * 18.;
		const double Head = FMath::SmoothStep(205., 308., Q.Z);
		FVector Offset = AcNarrowPassage::ChamberOffset(Q) * Cover;
		Offset.Y -= Roll * Bank * (Face + 21. * Head);
		Offset.Z -= Roll * Head * (10. + 19. * OutRib);
		OutRib = FMath::Lerp(OutRib, .25 + .6 * OutRib, Cover);
		return FinishThin(Base + Chart.InverseTransformVectorNoScale(Offset));
	}
	// Roll a projecting lip over the two top corners. The passage joins its
	// underside at the original plane. Leave the full width below head height.
	const FVector Local = P - Tile.Frame.GetTranslation();
	const double Join = Tile.IsGallery() ? Gallery.Join : FromDoor;
	if (Tile.IsGallery() && (Local.Z < 210. || Join >= 135.)) { return FinishThin(Base); }
	const double Across = Tile.IsFlatRoom() ? FMath::Min(FMath::Abs(Local.X), FMath::Abs(Local.Y)) :
		Tile.IsShaftHall() ? FMath::Max(0., FMath::Abs(Local.X) - 46.) :
		(Tile.IsMine() || Tile.IsRavine()) ? FMath::Min(FMath::Abs(Local.X), FMath::Abs(Local.Y)) :
		FMath::Abs(EdgeX < EdgeY ? Local.Y : Local.X);
	const double Corner = FMath::SmoothStep(42., 181., Across + 19. * Split);
	const double Lintel = FMath::SmoothStep(.01, 32., Join) * (1. - FMath::SmoothStep(43., 135., Join)) *
		FMath::SmoothStep(210., 310., Tile.IsGallery() ? Local.Z : P.Z) *
		(Tile.IsMine() || bLowVault ? 1. - FMath::SmoothStep(540., 600., P.Z) : 1.);
	const double Projection = bLowVault ? .61 : Gallery.HeaderScale;
	const double Lip = Projection * Lintel * (33. + 30. * Corner + 17. * Split);
	const double Drop = Projection * Lintel * (10. + 72. * Corner + 12. * Buckle);
	if (bJump)
	{
		// Wrap the outer lip around a square tunnel end. Leave the
		// actual return ring and the platform sill on their native plane.
		const FVector Side = EdgeX < EdgeY ? FVector::YAxisVector : FVector::XAxisVector;
		const double Turn = FMath::SmoothStep(215., 310., Local.Z) * Corner * Lintel;
		Base -= Side * FMath::Sign(FVector::DotProduct(Side, Local)) * (Turn * (76. + 9. * Fold));
	}
	return FinishThin(Base + Inward * Lip - FVector::UpVector * Drop);
}

// Keep the tangential roll of a doorway. Only ease the depth back to
// the original mounting plane around the bracket, flame and emitter.
static FVector FittedRelief(const FVector& Point, const AcDarkChamber::FTile& Tile,
	TConstArrayView<FTransform> Openings, double& OutRib)
{
	FVector Offset = DarkRelief(Point, Tile, Openings, OutRib);
	for (const AcDarkChamber::FWallFixture& Fixture : Tile.WallFixtures)
	{
		FVector Delta = (Point - Fixture.Plate) / Fixture.Scale;
		Delta.Z -= FMath::Clamp(Delta.Z, -40., 72.);
		const double Blend = 1. - FMath::SmoothStep(27., 105., Delta.Size());
		Offset -= Fixture.Normal * (Blend * FVector::DotProduct(Offset, Fixture.Normal));
	}
	return Offset;
}

static FProcMeshVertex DarkVertex(const FVector& Local, const FVector& Host, const AcDarkChamber::FTile& Tile,
	TConstArrayView<FTransform> Openings)
{
	const FTransform& Frame = Tile.Frame;
	const FVector P = Frame.TransformPosition(Local);
	const bool bFloor = Host.Z > .99;
	double Rib = 1.;
	const FVector Offset = bFloor ? FVector::ZeroVector : FittedRelief(P, Tile, Openings, Rib);
	FVector Normal = Frame.TransformVectorNoScale(Host);
	if (!bFloor)
	{
		const auto Bent = [&](const FVector& Axis)
		{
			double Unused = 0.;
			const FVector Ahead = FittedRelief(P + Axis * 8., Tile, Openings, Unused);
			const FVector Behind = FittedRelief(P - Axis * 8., Tile, Openings, Unused);
			return Axis + (Ahead - Behind) / 16.;
		};
		// At the shared edge take the finite differences in the same
		// tangent plane on both patches, including at coarser LODs.
		if (Tile.Gallery == AcDarkChamber::EGallery::WideJunction && FMath::Abs(Host.Z) < .7 &&
			FMath::IsNearlyEqual(Local.Y, FMath::Abs(Local.X), .01))
		{
			Normal = Frame.TransformVectorNoScale(FVector(-FMath::Sign(Local.X), -1., -.4).GetSafeNormal());
		}
		else if (FMath::IsNearlyZero(Host.Z))
		{
			for (const AcDarkChamber::FWallCorner& Corner : Tile.Corners)
			{
				if ((P - Corner.Foot).SizeSquared2D() < .01 && OnWallTurn(P, Tile, Corner))
				{
					Normal = Corner.Bisector;
					break;
				}
			}
		}
		const FVector Along = AcEnvCellPatch::Along(Normal);
		const FVector Up = FVector::CrossProduct(Normal, Along);
		Normal = FVector::CrossProduct(Bent(Along), Bent(Up)).GetSafeNormal();
	}
	FProcMeshVertex Vertex;
	Vertex.Position = Local + Frame.InverseTransformVectorNoScale(Offset);
	Vertex.Normal = Frame.InverseTransformVectorNoScale(Normal);
	Vertex.Tangent = FProcMeshTangent(AcEnvCellPatch::Along(Vertex.Normal), false);
	// Blue 0..192 gives the ochre rooms a shared measure of traffic,
	// with 255 reserved for the earlier chamber finishes.
	double Distance = 360.;
	if (bFloor)
	{
		const FVector Start = Tile.IsGallery() ? Frame.GetTranslation() : FVector::ZeroVector;
		for (const FVector& Exit : Tile.Exits)
		{
			Distance = FMath::Min(Distance, (P - FMath::ClosestPointOnSegment(P, Start, Exit)).Size2D());
		}
	}
	const int32 Route = Tile.IsOchre() ? FMath::RoundToInt(192. * Distance / 360.) : 255;
	int32 Course = Tile.bTallOctagon ? 255 : 0;
	double Door = PortalDistance(P, Tile);
	double FootHeight = P.Z;
	if (Tile.IsWidePassage())
	{
		Door = WidePassageReturn(Local, Tile);
		if (bFloor)
		{
			double Edge = 300. - FMath::Abs(Local.X);
			if (Tile.Gallery == AcDarkChamber::EGallery::WideJunction)
			{
				const FVector2D Corner(FMath::Max(0., Edge), FMath::Max(0., 300. - Local.Y));
				Edge = FMath::Min(300. + Local.Y, Corner.Size());
			}
			Course = FMath::RoundToInt(112. + .36 * Edge);
		}
	}
	else if (Tile.IsGallery())
	{
		const FGallerySample Sample = SampleGallery(P, Tile);
		Door = Sample.Join;
		FootHeight = Sample.Floor;
		// Green 32..112 blends into the floor on either level. Above
		// 112 it measures the first three metres away from the bank.
		if (Tile.IsOchre() || ((Tile.IsMine() || Tile.IsRavine() || Tile.IsShaftHall() || Tile.IsFlatRoom()) && bFloor))
		{
			Course = FMath::RoundToInt(bFloor ? 112. + .36 * FMath::Min(300., Sample.Edge) :
				112. - 80. * FMath::SmoothStep(0., 25., Sample.Floor));
		}
	}
	const bool bUpright = (Tile.IsRavine() || Tile.IsWidePassage()) ? FMath::Abs(Host.Z) < .7 : Host.Z == 0.;
	Vertex.Color = FColor(bUpright ? 255 : 0, Course, Route,
		FMath::RoundToInt(255. * Rib));
	Vertex.UV0 = FVector2D(Tile.PassageChart.TransformPosition(P)) / 100.;
	Vertex.UV1 = FVector2D(P.Z / 100., FMath::Min(300., Door) / 100.);
	if (Host.Z < -.99 && !Tile.ReflectedPools.IsEmpty())
	{
		// Door distance ends at three metres. Encode the reflected footprint
		// above that range on the lid only. At 15 m the next tile cannot see
		// this pool, so its contribution must already be zero at that edge.
		double Exposure = 0.;
		for (const FVector& Pool : Tile.ReflectedPools)
		{
			Exposure += 1. - FMath::SmoothStep(0., 1450., FVector::Dist2D(P, Pool));
		}
		Vertex.UV1.Y = 3. + FMath::Min(1., Exposure * .55);
	}
	if (Tile.IsMine() || Tile.IsRavine())
	{
		// Wall UVs sum the two axes. Turn the whole chart by half an
		// octant so neither diagonal collapses to one column of texels.
		Vertex.UV0 = FVector2D(.92388 * P.X - .38268 * P.Y, .38268 * P.X + .92388 * P.Y) / 100.;
	}
	// Where the projection reverses, equal distances on either
	// face can sample the very same stone. Let the grain climb
	// through the bend, keeping the shared edge and foot fixed.
	if (Host.Z == 0.)
	{
		for (const AcDarkChamber::FWallCorner& Corner : Tile.Corners)
		{
			const FVector Delta = P - Corner.Foot;
			if (Delta.SizeSquared2D() >= 260. * 260. || !OnWallTurn(P, Tile, Corner)) { continue; }
			const FVector Tangent = FVector::CrossProduct(Corner.Bisector, FVector::UpVector);
			const double Run = FVector::DotProduct(Delta, Tangent);
			const double Falloff = 1. - FMath::SmoothStep(15., 260., Delta.Size2D());
			const double Drift = FMath::PerlinNoise2D(FVector2D(P.Z / 114., (P.X - P.Y) / 153.));
			const double Slip = Run * Falloff * WallTurnWeight(P, Tile, Corner, FootHeight) / 100.;
			Vertex.UV0.X += Slip * (.16 + .19 * Drift);
			Vertex.UV1.X += Slip * (.43 - .24 * Drift);
			break;
		}
	}
	return Vertex;
}

TArray<FProcMeshSection> AcDarkChamber::Build(const FAcEnvCell& Cell, const FTile& Tile, TConstArrayView<FTransform> Openings)
{
	if (Tile.IsBankedRoom()) { return BuildBankedRoom(Cell, Tile, Openings); }
	TArray<FVector> Rim;
	TArray<FTransform, TInlineAllocator<2>> RoomCharts;
	for (const FTransform& Chart : Openings)
	{
		AcNarrowPassage::AppendChamberRim(Chart, Rim);
		RoomCharts.Add(Tile.Frame.Inverse() * Chart);
	}
	TArray<FProcMeshSection> Levels;
	Levels.SetNum(3);
	const bool bBridge = Tile.IsRavine() && Tile.Frame.GetTranslation().Z == 0. && Cell.Surfaces.Contains(0x0800017Cu);
	for (const FAcEnvCellPatch& Patch : Cell.Patches)
	{
		const FVector Along = AcEnvCellPatch::Along(Patch.Normal);
		const FVector Up = FVector::CrossProduct(Patch.Normal, Along);
		TArray<FVector> Points;
		for (const FVector2D& UV : Patch.Outline)
		{
			Points.Add((Patch.Normal * Patch.Distance + Along * UV.X + Up * UV.Y) * FVector(100., -100., 100.));
		}
		const FVector Normal = Patch.Normal * FVector(1., -1., 1.);
		const auto MakeVertex = [&](const FVector& Local) { return DarkVertex(Local, Normal, Tile, RoomCharts); };
		// The lower walk and outer walls still meet neighbouring cells.
		if (bBridge && !FMath::IsNearlyEqual(Patch.Distance, -5., .002) &&
			(Normal.Z < .99 || Patch.Distance > 5.) && Points.Num() >= 3)
		{
			AddBridgePanel(Levels, Points, Normal, Tile.Frame, MakeVertex);
			continue;
		}
		const double Spacing = Normal.Z > .99 ? 73. : Normal.Z < -.99 ? 32. : (Tile.IsMine() || Tile.IsRavine()) ? 26. : 15.;
		AcExcavatedPassageMesh::AddChamberPanel(Levels, Points, Spacing, (Tile.IsMine() || Tile.IsRavine()) ? 24. : 16., MakeVertex, Rim);
	}
	return Levels;
}
