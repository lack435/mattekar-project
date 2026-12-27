#include "AcDarkChamber.h"

#include "AcEnvCellPatch.h"
#include "AcExcavatedChamberFit.h"
#include "AcExcavatedPassageMesh.h"
#include "AcNarrowPassage.h"
#include "AcVaultedChamber.h"
#include "Math/Box.h"
#include "Math/RotationMatrix.h"
#include "ProceduralMeshComponent.h"

// The banked caves share a ten-metre grid, including mirrored split entrances,
// diagonal corners and paired ramps. Only classify surfaces the cell draws.
// In particular, the two halves of a door can have different finishes.
static bool IsBankedShape(uint32 Shape)
{
	const uint32 Family = Shape >> 16;
	return (Family >= 0x1EC && Family <= 0x1EF) ||
		(Family >= 0x276 && Family <= 0x277) ||
		(Family >= 0x27A && Family <= 0x286) ||
		(Family >= 0x288 && Family <= 0x299) || Family == 0x2AE ||
		(Family >= 0x41D && Family <= 0x422);
}

static bool IsSlantedPassage(uint32 Shape)
{
	return (Shape >= 0x190 && Shape <= 0x196) || Shape == 0x1E6;
}

// On the raised crossing the floor slot also lines the underside of
// the bridge. Keep both walks, six metres apart, on their own planes.
static bool IsRaisedCrossing(uint32 Shape)
{
	return Shape == 0x51 || Shape == 0x52 || Shape == 0x6C || Shape == 0x7A ||
		Shape == 0x88 || Shape == 0x96 || Shape == 0xA1 || Shape == 0xA3 ||
		Shape == 0xE8 || Shape == 0x147 || Shape == 0x14A || Shape == 0x14D;
}

// These bays are cut into several cells at one origin. A partition
// can have two exposed faces only 40 cm apart. Some are just the
// stone intrados above an opening lined with a different material.
static bool IsCutBay(uint32 Shape)
{
	return Shape == 0xFD || (Shape >= 0x1F0 && Shape <= 0x1F3) ||
		Shape == 0x1F6 || Shape == 0x1F9 || Shape == 0x1FD ||
		Shape == 0x207 || Shape == 0x221 || (Shape >= 0x22B && Shape <= 0x22F) ||
		Shape == 0x231 || Shape == 0x234 || Shape == 0x265 || Shape == 0x269 ||
		Shape == 0x26E || Shape == 0x273 || Shape == 0x274 || (Shape >= 0x2C7 && Shape <= 0x2CC) ||
		Shape == 0x2DF || Shape == 0x2E9 || Shape == 0x31B ||
		Shape == 0x425 || Shape == 0x516 || Shape == 0x547 || Shape == 0x57E ||
		Shape == 0x585 || Shape == 0x586 || Shape == 0x58C || Shape == 0x58F ||
		Shape == 0x611 || Shape == 0x615 || Shape == 0x619 || Shape == 0x61A ||
		Shape == 0x61C || Shape == 0x61D || Shape == 0x626;
}

static bool HasCutFinish(const FAcEnvCell& Cell, bool bOchre)
{
	if (Cell.Patches.IsEmpty() || Cell.Portals.IsEmpty()) { return false; }
	for (const FAcEnvCellPatch& Patch : Cell.Patches)
	{
		if (!Cell.Surfaces.IsValidIndex(Patch.Slot) || Patch.Outline.Num() < 3) { return false; }
		const uint32 Finish = Cell.Surfaces[Patch.Slot];
		if (bOchre)
		{
			if ((Finish < 0x08000245u || Finish > 0x0800024Au) &&
				Finish != AcDarkChamber::OchreRoof && Finish != 0x080004E7u) { return false; }
		}
		else if ((Finish < AcDarkChamber::FloorSurface || Finish > 0x0800017Du) &&
			Finish != 0x0800018Au && Finish != 0x080003B8u && Finish != 0x080003B9u) { return false; }
	}
	return true;
}

static bool HasStoneFaces(const FAcEnvCell& Cell, bool bOchre, bool bBank)
{
	if (Cell.Patches.IsEmpty()) { return false; }
	for (const FAcEnvCellPatch& Patch : Cell.Patches)
	{
		if (!Cell.Surfaces.IsValidIndex(Patch.Slot) || Patch.Outline.Num() < 3) { return false; }
		const uint32 Finish = Cell.Surfaces[Patch.Slot];
		if (!bBank)
		{
			// The five-metre passages share a wall finish with split
			// galleries. Only the inward-leaning walls belong here.
			if (!bOchre && Finish == 0x0800017Du && IsSlantedPassage(Cell.ShapeKey >> 16) &&
				Patch.Normal.Z < -.1 && Patch.Normal.Z > -.23) { continue; }
			// Follow planar walls (including clipped corners), level floors
			// and caps. The raised crossing has a separate upper tread.
			if (Finish == (bOchre ? AcDarkChamber::OchreFloor : AcDarkChamber::FloorSurface))
			{
				if (IsRaisedCrossing(Cell.ShapeKey >> 16) && (Patch.Normal.Z < 0. ||
					(Patch.Normal.Z > .999 && FMath::IsNearlyEqual(Patch.Distance, 6., .002)))) { continue; }
				if (Patch.Normal.Z < .999 || !FMath::IsNearlyZero(Patch.Distance, .002)) { return false; }
			}
			else if (Finish != (bOchre ? AcDarkChamber::OchreWall : 0x0800017Bu) &&
				Finish != (bOchre ? AcDarkChamber::OchreUpperWall : 0x0800018Au) &&
				Finish != (bOchre ? AcDarkChamber::OchreRoof : 0x0800017Cu)) { return false; }
			else if (Patch.Normal.Z > .01) { return false; }
			continue;
		}
		if (bOchre)
		{
			if (Finish == 0x08000245u && (Cell.ShapeKey >> 16) == 0x1E7) { continue; }
			if ((Finish < 0x08000246u || Finish > 0x0800024Au) && Finish != AcDarkChamber::OchreRoof) { return false; }
		}
		else if (Finish != AcDarkChamber::FloorSurface && Finish != 0x0800017Bu && Finish != 0x0800017Cu &&
			Finish != 0x0800018Au && Finish != 0x080003B8u && Finish != 0x080003B9u) { return false; }
	}
	return true;
}

// The charcoal walk runs partway up the bank. Only the upper faces
// carry the iron stain. Unused wall slots on a passage do not count.
static bool HasIronBank(const FAcEnvCell& Cell)
{
	if (!Cell.Surfaces.Contains(0x0800024Bu)) { return false; }
	bool bWalk = false;
	bool bWall = false;
	for (const FAcEnvCellPatch& Patch : Cell.Patches)
	{
		if (!Cell.Surfaces.IsValidIndex(Patch.Slot) || Patch.Outline.Num() < 3) { return false; }
		const uint32 Finish = Cell.Surfaces[Patch.Slot];
		if (Finish == AcDarkChamber::FloorSurface && Patch.Normal.Z > .5) { bWalk = true; }
		else if (Finish == 0x0800024Bu && Patch.Normal.Z < .01) { bWall = true; }
		// The outside lane of a broad ramp has a triangular return
		// above the iron band, coplanar with the side of the grade.
		else if ((Cell.ShapeKey == 0x041E0000 || Cell.ShapeKey == 0x041F0000) &&
			Finish == 0x080003B8u && Patch.Outline.Num() == 3 &&
			FMath::Abs(Patch.Normal.X) > .999 && FMath::IsNearlyEqual(Patch.Distance, -5., .002)) { continue; }
		else { return false; }
	}
	return bWalk && bWall;
}

static bool IsBankDoor(const FAcEnvCell& Cell)
{
	const uint32 Shape = Cell.ShapeKey >> 16;
	return (Shape >= 0x1EC && Shape <= 0x1EF) || (Shape >= 0x288 && Shape <= 0x28B);
}

// The outer half of a mineral doorway can use the bank texture on
// the splayed jambs. It shares a cap with the inner half and keeps
// the passage material, including the blend through the opening.
static bool IsBankLining(const FAcEnvCell& Cell)
{
	if (!IsBankDoor(Cell)) { return false; }
	bool bArch = false;
	bool bWalk = false;
	for (const FAcEnvCellPatch& Patch : Cell.Patches)
	{
		if (!Cell.Surfaces.IsValidIndex(Patch.Slot) || Patch.Outline.Num() < 3) { return false; }
		const uint32 Finish = Cell.Surfaces[Patch.Slot];
		if (Finish == 0x080003B8u && Patch.Normal.Z < 0.) { bArch = true; }
		else if (Finish == AcDarkChamber::FloorSurface && Patch.Normal.Z > .5) { bWalk = true; }
		else if ((Finish != 0x0800024Bu && Finish != 0x080003B9u) || FMath::Abs(Patch.Normal.Z) > .5) { return false; }
	}
	return bArch && bWalk;
}

static bool HasBankFinish(const FAcEnvCell& Cell, bool bOchre)
{
	return IsBankedShape(Cell.ShapeKey) && (HasStoneFaces(Cell, bOchre, true) ||
		(!bOchre && (HasIronBank(Cell) || IsBankLining(Cell))));
}

static bool ConnectedStone(const FAcEnvCell& Cell, bool bOchre)
{
	const uint32 Shape = Cell.ShapeKey >> 16;
	if (IsCutBay(Shape)) { return HasCutFinish(Cell, bOchre); }
	const bool bBank = IsBankedShape(Cell.ShapeKey) || Shape == 0x1E7;
	// Plain squares, diagonal end bays and their upper courses.
	if (!bBank && Shape > 0xE8 && Shape != 0x11B && Shape != 0x147 && !(Shape >= 0x14A && Shape <= 0x170) &&
		!(Shape >= 0x197 && Shape <= 0x1DD) && !IsSlantedPassage(Shape)) { return false; }
	return HasStoneFaces(Cell, bOchre, bBank);
}

bool AcDarkChamber::IsBankedRoomCandidate(const FAcEnvCell& Cell)
{
	return (Cell.Surfaces.Contains(FloorSurface) || Cell.Surfaces.Contains(OchreFloor) ||
		Cell.Surfaces.Contains(OchreRoof) || Cell.Surfaces.Contains(0x0800017Cu)) &&
		(IsBankedShape(Cell.ShapeKey) || ConnectedStone(Cell, false) || ConnectedStone(Cell, true));
}

TArray<FVector> AcDarkChamber::BankOutline(const FAcEnvCellPatch& Patch)
{
	const FVector Along = AcEnvCellPatch::Along(Patch.Normal);
	const FVector Up = FVector::CrossProduct(Patch.Normal, Along);
	TArray<FVector> Points;
	for (const FVector2D& UV : Patch.Outline)
	{
		Points.Add((Patch.Normal * Patch.Distance + Along * UV.X + Up * UV.Y) * FVector(100., -100., 100.));
	}
	return Points;
}

static bool IsBankRamp(const FAcEnvCell& Cell)
{
	return Cell.ShapeKey >= 0x041D0000u && Cell.ShapeKey <= 0x041F0000u;
}

// The bank owns both halves of its doorway. From a plain room the
// same opening can lead to the walk and the strip over its arch.
static bool MeetsBankDoor(const FAcEnvCell& Cell, const FAcEnvCell& Other)
{
	return !IsBankedShape(Cell.ShapeKey) && IsBankDoor(Other) &&
		FVector::DistSquared2D(Cell.AcPos, Other.AcPos) > .0001;
}

static bool HasBankReturn(const FAcEnvCell& Cell, uint16 Index, const FAcEnvCellPortal& Link, const FAcEnvCell& Other)
{
	if (AcChamberFit::Reciprocal(Other, Index, Link, Cell)) { return true; }
	// Several cutouts can share a single return. Require a coplanar
	// overlap in both dimensions, even when the two origins differ.
	if (IsCutBay(Cell.ShapeKey >> 16) || IsCutBay(Other.ShapeKey >> 16) || MeetsBankDoor(Cell, Other))
	{
		const auto Bounds = [](const FAcEnvCell& Part, const FAcEnvCellPortal& Portal)
		{
			FBox Box(ForceInit);
			Box += Part.AcPos + Part.AcRot.RotateVector(Portal.Min);
			Box += Part.AcPos + Part.AcRot.RotateVector(Portal.Max);
			return Box;
		};
		const FBox Front = Bounds(Cell, Link);
		for (const FAcEnvCellPortal& Back : Other.Portals)
		{
			if (!Back.bHasBounds || Back.OtherCell != Index) { continue; }
			const FBox Rear = Bounds(Other, Back);
			const FVector Span = Front.Max.ComponentMin(Rear.Max) - Front.Min.ComponentMax(Rear.Min);
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				if (Front.GetSize()[Axis] < .002 && Rear.GetSize()[Axis] < .002 &&
					Span[Axis] > -.002 && Span[(Axis + 1) % 3] > .01 && Span[(Axis + 2) % 3] > .01) { return true; }
			}
		}
		return false;
	}
	// At a ramp one full-height polygon faces two independent returns.
	// Their XY centres coincide, but each return spans only part of its height.
	if (!IsBankRamp(Cell) && !IsBankRamp(Other) && Cell.ShapeKey != 0x04200000 && Other.ShapeKey != 0x04200000)
	{
		return false;
	}
	const FVector Center = Cell.AcPos + Cell.AcRot.RotateVector((Link.Min + Link.Max) * .5);
	for (const FAcEnvCellPortal& Back : Other.Portals)
	{
		if (!Back.bHasBounds || Back.OtherCell != Index) { continue; }
		const FVector Return = Other.AcPos + Other.AcRot.RotateVector((Back.Min + Back.Max) * .5);
		const double Bottom = FMath::Max(Cell.AcPos.Z + Link.Min.Z, Other.AcPos.Z + Back.Min.Z);
		const double Top = FMath::Min(Cell.AcPos.Z + Link.Max.Z, Other.AcPos.Z + Back.Max.Z);
		if (FVector::DistSquared2D(Center, Return) < .0004 && Top - Bottom >= 2.99) { return true; }
	}
	return false;
}

static void SetBankTile(AcDarkChamber::FTile& Tile, const FTransform& Frame, bool bOchre, bool bPinned,
	TConstArrayView<AcDarkChamber::FPanel> Edges, TConstArrayView<FVector> Doors,
	TConstArrayView<AcDarkChamber::FWalkFold> Folds)
{
	Tile.Frame = Frame;
	Tile.Gallery = bOchre ? AcDarkChamber::EGallery::OchreBankedRoom : AcDarkChamber::EGallery::BankedRoom;
	Tile.bPinnedPortals = bPinned;
	const FVector Base = Frame.GetTranslation();
	for (const AcDarkChamber::FWalkFold& Fold : Folds)
	{
		if (FVector::Dist2D(Base, FMath::ClosestPointOnSegment(Base, Fold.Start, Fold.End)) < 1200.)
		{
			Tile.WalkFolds.Add(Fold);
		}
	}
	for (const AcDarkChamber::FPanel& Edge : Edges)
	{
		if (FVector::Dist2D(Base, Edge.Base) < 1020. + Edge.HalfWidth) { Tile.Panels.Add(Edge); }
	}
	for (const FVector& Door : Doors)
	{
		if (FVector::Dist2D(Base, Door) < 1550.) { Tile.Exits.Add(Door); }
	}
}

// Fit from any layer. The reciprocal link provides the local index even
// during the light survey, which starts with only a cell reference.
static bool BankIndex(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell, uint16& OutIndex)
{
	for (const FAcEnvCellPortal& Link : Cell.Portals)
	{
		const FAcEnvCell* Next = FindCell(Link.OtherCell);
		if (!Next) { continue; }
		for (const FAcEnvCellPortal& Back : Next->Portals)
		{
			if (FindCell(Back.OtherCell) == &Cell)
			{
				OutIndex = Back.OtherCell;
				return true;
			}
		}
	}
	return false;
}

static bool ExistingBankFit(TConstArrayView<uint16> Indices, TFunctionRef<const FAcEnvCell*(uint16)> FindCell, bool bOchre)
{
	const auto Lookup = [&FindCell](uint32 Id) { return FindCell(static_cast<uint16>(Id)); };
	bool bEntry = false;
	bool bExit = false;
	bool bMiddle = false;
	for (const uint16 Index : Indices)
	{
		const FAcEnvCell& Cell = *FindCell(Index);
		bEntry |= Cell.ShapeKey == 0x01EC0000;
		bExit |= Cell.ShapeKey == 0x028B0001;
		bMiddle |= Cell.ShapeKey == 0x02800000;
		if (bOchre)
		{
			TMap<uint32, int32> Found;
			if (Cell.ShapeKey == 0x01EC0000 && AcChamberFit::HasOchreCorner(Cell) &&
				AcChamberFit::MeasureSmallChamber(Index, Lookup, Found)) { return true; }
			if (AcChamberFit::IsSideChamberCenter(Cell) && AcChamberFit::MeasureSideChamber(Index, Lookup, Found)) { return true; }
		}
	}
	// The fitted three-by-three has a corner entry and a side exit.
	// Its approach, matching ceiling and light slots stay together.
	return !bOchre && Indices.Num() == 20 && bMiddle && bEntry && bExit;
}

static FTransform BankFrame(const FAcEnvCell& Cell, const FAcEnvCell& Root)
{
	const FVector Axis = Root.AcRot.UnrotateVector(Cell.AcRot.RotateVector(FVector::XAxisVector));
	const FVector Offset = Root.AcRot.UnrotateVector(Cell.AcPos - Root.AcPos) * FVector(100., -100., 100.);
	const double Yaw = 90. * FMath::RoundToInt(FMath::Atan2(-Axis.Y, Axis.X) / UE_HALF_PI);
	return FTransform(FRotator(0., Yaw, 0.), Offset.GridSnap(10.));
}

// Store the toe of the bank as a segment. The flat walk on either side
// of a tile seam needs the same measure of its distance from the slope.
static void AddBankEdges(const FAcEnvCell& Cell, const FTransform& Frame, TArray<AcDarkChamber::FPanel>& Edges,
	bool bIncludeWalls = false)
{
	// The top of a flight is open floor. Its sloping shoulders supply
	// the actual foot lines in FindWalkFolds.
	if (IsBankRamp(Cell)) { return; }
	for (const FAcEnvCellPatch& Patch : Cell.Patches)
	{
		if (Patch.Normal.Z < (bIncludeWalls ? -.4 : .1) || Patch.Normal.Z > .99) { continue; }
		const TArray<FVector> Points = AcDarkChamber::BankOutline(Patch);
		for (int32 Index = 0; Index < Points.Num(); ++Index)
		{
			const FVector A = Points[Index];
			const FVector B = Points[(Index + 1) % Points.Num()];
			if (FMath::Abs(A.Z) > .1 || FMath::Abs(B.Z) > .1 || (B - A).Size() < 5.) { continue; }
			const FVector Along = Frame.TransformVectorNoScale(B - A);
			AcDarkChamber::FPanel& Edge = Edges.AddDefaulted_GetRef();
			Edge.Base = Frame.TransformPosition((A + B) * .5);
			Edge.Normal = FVector::CrossProduct(Along, FVector::UpVector).GetSafeNormal();
			Edge.HalfWidth = Along.Size() * .5;
		}
	}
}

// A single ramp edge can meet two floor panels or a turned corner.
// Intersect the actual segments so an open side never grows a bevel.
static TArray<AcDarkChamber::FWalkFold> FindWalkFolds(TConstArrayView<uint16> Members,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell, const FAcEnvCell& Root)
{
	TSet<uint16> NearRamp;
	for (const uint16 Id : Members)
	{
		const FAcEnvCell& Part = *FindCell(Id);
		if (!IsBankRamp(Part)) { continue; }
		NearRamp.Add(Id);
		for (const FAcEnvCellPortal& Link : Part.Portals) { NearRamp.Add(Link.OtherCell); }
	}
	struct FEdge
	{
		FVector A = FVector::ZeroVector;
		FVector B = FVector::ZeroVector;
		FVector Normal = FVector::ZeroVector;
		bool bRamp = false;
	};
	TArray<FEdge> RampEdges;
	TArray<AcDarkChamber::FWalkFold> Folds;
	const auto AddEdges = [&](const FAcEnvCell& Part, TArray<FEdge>& Edges, bool bShoulder)
	{
		const FTransform Frame = BankFrame(Part, Root);
		const bool bRamp = IsBankRamp(Part);
		for (const FAcEnvCellPatch& Patch : Part.Patches)
		{
			// The raised shoulder runs directly into the vertical side
			// of the ramp. Include that return, never an unrelated wall.
			if (Patch.Normal.Z < .5 && !((bRamp || bShoulder) && FMath::Abs(Patch.Normal.Z) < .001)) { continue; }
			if (bShoulder && Patch.Normal.Z > .99) { continue; }
			const FVector Normal = Frame.TransformVectorNoScale(Patch.Normal * FVector(1., -1., 1.));
			const TArray<FVector> Points = AcDarkChamber::BankOutline(Patch);
			for (int32 I = 0; I < Points.Num(); ++I)
			{
				const FVector A = Frame.TransformPosition(Points[I]);
				const FVector B = Frame.TransformPosition(Points[(I + 1) % Points.Num()]);
				const FVector Along = (B - A).GetSafeNormal();
				if (bShoulder && FMath::Abs(Along.Z) > .001) { continue; }
				for (const FEdge& Other : Edges)
				{
					if (bShoulder && (Normal.Z > .5) == (Other.Normal.Z > .5)) { continue; }
					if (Other.Normal.Equals(Normal, .001) ||
						FVector::CrossProduct(Other.A - A, Along).SizeSquared() > .01 ||
						FVector::CrossProduct(Other.B - A, Along).SizeSquared() > .01) { continue; }
					const double First = FVector::DotProduct(Other.A - A, Along);
					const double Last = FVector::DotProduct(Other.B - A, Along);
					const double Start = FMath::Max(0., FMath::Min(First, Last));
					const double End = FMath::Min((B - A).Size(), FMath::Max(First, Last));
					if (End - Start < 5.) { continue; }
					if (FVector::DotProduct(Normal, Other.Normal) < -.01) { continue; }
					const bool bFoot = bRamp && Other.bRamp && Normal.Z > .5 && Other.Normal.Z > .5 && FMath::Abs(Along.Z) > .1;
					Folds.Add({A + Start * Along, A + End * Along, (Normal + Other.Normal).GetSafeNormal(), bFoot, bShoulder});
				}
				Edges.Add({A, B, Normal, bRamp});
			}
		}
	};
	TArray<FEdge> ShoulderEdges;
	for (const uint16 Id : Members)
	{
		const FAcEnvCell& Part = *FindCell(Id);
		if (NearRamp.Contains(Id)) { AddEdges(Part, RampEdges, false); }
		// The sloped bank and its upright continuation share a local
		// crest. Never bridge the opening or search distant wall cells.
		if (IsBankedShape(Part.ShapeKey) && !IsBankRamp(Part) && Part.Surfaces.Contains(AcDarkChamber::FloorSurface))
		{
			ShoulderEdges.Reset();
			AddEdges(Part, ShoulderEdges, true);
		}
	}
	return Folds;
}

bool AcDarkChamber::FChamberSurvey::MeasureBankedRoom(const FAcEnvCell& Cell,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell, FTile& OutTile)
{
	if (!IsBankedShape(Cell.ShapeKey)) { return false; }
	uint16 Index = 0;
	if (!BankIndex(Cell, FindCell, Index)) { return false; }
	if (const FTile* Known = BankedTiles.Find(Index))
	{
		OutTile = *Known;
		return true;
	}
	const bool bOchre = HasBankFinish(Cell, true);
	if (!bOchre && !HasBankFinish(Cell, false)) { return false; }
	TArray<uint16> Members{Index};
	bool bFloor = false;
	bool bRoof = false;
	bool bIron = false;
	TArray<uint16, TInlineAllocator<4>> CharcoalCaps;
	for (int32 Next = 0; Next < Members.Num(); ++Next)
	{
		const FAcEnvCell& Part = *FindCell(Members[Next]);
		bIron |= !bOchre && HasIronBank(Part);
		if (!bOchre && Part.Patches.ContainsByPredicate([&Part](const FAcEnvCellPatch& Patch)
			{ return Patch.Normal.Z < -.5 && Part.Surfaces[Patch.Slot] == 0x0800017Cu; }))
		{
			CharcoalCaps.Add(Members[Next]);
		}
		bFloor |= Part.Surfaces.Contains(bOchre ? OchreFloor : FloorSurface);
		bRoof |= Part.Surfaces.Contains(bOchre ? OchreRoof : 0x0800017Cu);
		for (const FAcEnvCellPortal& Link : Part.Portals)
		{
			const FAcEnvCell* Other = FindCell(Link.OtherCell);
			if (!Other || !Link.bHasBounds) { return false; }
			if (!HasBankFinish(*Other, bOchre))
			{
				// A corridor may meet both pieces of a mouth with one polygon.
				// A non-Earthen door lining stays native at that boundary.
				if (IsBankDoor(Part) && (!IsBankedShape(Other->ShapeKey) ||
					(Part.ShapeKey >> 16) == (Other->ShapeKey >> 16))) { continue; }
				return false;
			}
			if (!HasBankReturn(Part, Members[Next], Link, *Other)) { return false; }
			Members.AddUnique(Link.OtherCell);
			if (Members.Num() > 64) { return false; }
		}
	}
	if (!bFloor || !bRoof || ExistingBankFit(Members, FindCell, bOchre)) { return false; }
	Members.Sort();
	const FAcEnvCell* Origin = FindCell(Members[0]);
	if (bIron)
	{
		for (const uint16 Id : Members)
		{
			const FAcEnvCell& Part = *FindCell(Id);
			if (Part.AcPos.Z < Origin->AcPos.Z) { Origin = &Part; }
		}
		// Match each column independently. The interior of a wide room
		// has plain walks, and split doorway linings add no new column.
		TSet<uint16> PairedCaps;
		for (const uint16 Id : Members)
		{
			const FAcEnvCell& Part = *FindCell(Id);
			if (CharcoalCaps.Contains(Id))
			{
				for (const FAcEnvCellPatch& Patch : Part.Patches)
				{
					if (Part.Surfaces[Patch.Slot] != 0x0800017Cu) { return false; }
				}
				continue;
			}
			if (!FMath::IsNearlyEqual(Part.AcPos.Z, Origin->AcPos.Z, .002)) { return false; }
			if (IsBankLining(Part)) { continue; }
			if (!HasIronBank(Part))
			{
				for (const FAcEnvCellPatch& Patch : Part.Patches)
				{
					if (Part.Surfaces[Patch.Slot] != FloorSurface || Patch.Normal.Z <= .5) { return false; }
				}
			}
			const FAcEnvCellPortal* Above = Part.Portals.FindByPredicate([&](const FAcEnvCellPortal& Portal)
			{
				return CharcoalCaps.Contains(Portal.OtherCell) &&
					FindCell(Portal.OtherCell)->AcPos.Equals(Part.AcPos + FVector(0., 0., 6.), .002);
			});
			if (!Above || PairedCaps.Contains(Above->OtherCell)) { return false; }
			PairedCaps.Add(Above->OtherCell);
		}
		if (PairedCaps.Num() != CharcoalCaps.Num()) { return false; }
	}
	const FAcEnvCell& Root = *Origin;
	TArray<FPanel> Edges;
	TArray<FVector> Doors;
	for (const uint16 Id : Members)
	{
		const FAcEnvCell& Part = *FindCell(Id);
		const FTransform Frame = BankFrame(Part, Root);
		if (!AcChamberFit::FitsConnectorFrame(Root, Frame, Part)) { return false; }
		AddBankEdges(Part, Frame, Edges);
		if (IsBankDoor(Part))
		{
			for (const FAcEnvCellPortal& Link : Part.Portals)
			{
				if (Members.Contains(Link.OtherCell)) { continue; }
				const FVector Center = (Link.Min + Link.Max) * FVector(50., -50., 0.);
				if (Center.Size2D() > 490.) { Doors.AddUnique(Frame.TransformPosition(Center).GridSnap(1.)); }
			}
		}
	}
	const TArray<FWalkFold> Folds = FindWalkFolds(Members, FindCell, Root);
	for (const uint16 Id : Members)
	{
		FTile& Tile = BankedTiles.Add(Id);
		SetBankTile(Tile, BankFrame(*FindCell(Id), Root), bOchre, false, Edges, Doors, Folds);
		Tile.bIronBank = bIron && (CharcoalCaps.Contains(Id) || HasIronBank(*FindCell(Id)));
	}
	FindBankOutcrops(Members, FindCell, BankedTiles);
	OutTile = BankedTiles.FindChecked(Index);
	return true;
}

// The upper bay sees one ten-metre hole. The deck and both side
// openings below it each return through just part of that hole.
static bool HasDeckReturn(const FAcEnvCell& Cell, uint16 Id, const FAcEnvCellPortal& Link, const FAcEnvCell& Other)
{
	const bool bAbove = FMath::IsNearlyEqual(Cell.AcPos.Z, Other.AcPos.Z + 6., .002);
	const FAcEnvCell& Lower = bAbove ? Other : Cell;
	const FAcEnvCell& Upper = bAbove ? Cell : Other;
	if (!IsRaisedCrossing(Lower.ShapeKey >> 16) ||
		!Upper.AcPos.Equals(Lower.AcPos + FVector(0., 0., 6.), .002)) { return false; }
	for (const FAcEnvCellPortal& Back : Other.Portals)
	{
		if (!Back.bHasBounds || Back.OtherCell != Id) { continue; }
		const FAcEnvCellPortal& Hole = bAbove ? Link : Back;
		const FAcEnvCellPortal& Part = bAbove ? Back : Link;
		if (Hole.Min.Equals(FVector(-5., -5., 0.), .002) && Hole.Max.Equals(FVector(5., 5., 0.), .002) &&
			FMath::IsNearlyEqual(Part.Min.Z, 6., .002) && FMath::IsNearlyEqual(Part.Max.Z, 6., .002) &&
			FMath::Abs(Part.Min.X) <= 5.002 && FMath::Abs(Part.Min.Y) <= 5.002 &&
			FMath::Abs(Part.Max.X) <= 5.002 && FMath::Abs(Part.Max.Y) <= 5.002) { return true; }
	}
	return false;
}

// A six-way opening is air, not another surface or a light recipient.
// The lid above it still belongs to the room below.
static bool IsOpenStorey(const FAcEnvCell& Cell)
{
	return (Cell.ShapeKey == 0x006B0000 || Cell.ShapeKey == 0x027F0000) &&
		Cell.Patches.IsEmpty() && Cell.Portals.Num() == 6;
}

// A bank may change finish halfway up its wall. Match only drawn
// patches and require the other half of the same vertical bay. A
// passage using the same stone on its own is not part of the room.
static const FAcEnvCell* BankLayer(const FAcEnvCell& Cell, bool bAbove,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	const FAcEnvCell* Layer = &Cell;
	for (;;)
	{
		const FAcEnvCell* Next = nullptr;
		for (const FAcEnvCellPortal& Link : Layer->Portals)
		{
			const FAcEnvCell* Part = FindCell(Link.OtherCell);
			if (!Part || FVector::DistSquared2D(Part->AcPos, Layer->AcPos) > .0001) { continue; }
			// The sloping roof at the toe of a ramp is based a storey
			// higher than a flat cap. Its return still meets the walk.
			const double Rise = bAbove ? Part->AcPos.Z - Layer->AcPos.Z : Layer->AcPos.Z - Part->AcPos.Z;
			const uint32 Upper = (bAbove ? Part : Layer)->ShapeKey >> 16;
			if (FMath::IsNearlyEqual(Rise, 6., .002) ||
				(Upper >= 0x420 && Upper <= 0x422 && FMath::IsNearlyEqual(Rise, 12., .002)))
			{
				Next = Part;
				break;
			}
		}
		if (!Next || !IsOpenStorey(*Next)) { return Next; }
		Layer = Next;
	}
}

static bool IsIronCrown(const FAcEnvCell& Cell)
{
	if (!IsBankedShape(Cell.ShapeKey) || Cell.Patches.IsEmpty()) { return false; }
	for (const FAcEnvCellPatch& Patch : Cell.Patches)
	{
		if (!Cell.Surfaces.IsValidIndex(Patch.Slot) || Patch.Outline.Num() < 3 ||
			Cell.Surfaces[Patch.Slot] != 0x0800017Cu || Patch.Normal.Z >= .01) { return false; }
	}
	return true;
}

// Follow charcoal courses to the crown, or stop at the stone wall
// above a doorway. An ice wall directly on a mineral bank is a fixed
// boundary: the lower bay fits independently and the ice stays native.
static bool HasIronBankSupport(const FAcEnvCell& Body, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	const FAcEnvCell* Top = BankLayer(Body, true, FindCell);
	while (Top && IsBankedShape(Top->ShapeKey) && !Top->Patches.IsEmpty())
	{
		if (IsIronCrown(*Top)) { return true; }
		bool bIce = true;
		bool bCharcoal = true;
		for (const FAcEnvCellPatch& Patch : Top->Patches)
		{
			if (Patch.Outline.Num() < 3 || !Top->Surfaces.IsValidIndex(Patch.Slot) ||
				FMath::Abs(Patch.Normal.Z) > .01) { return false; }
			bIce &= Top->Surfaces[Patch.Slot] == 0x080003CEu;
			bCharcoal &= Top->Surfaces[Patch.Slot] == 0x0800018Au;
		}
		if (bIce)
		{
			return FMath::IsNearlyEqual(Top->AcPos.Z - Body.AcPos.Z, 6., .002) &&
				BankLayer(*Top, false, FindCell) == &Body;
		}
		if (!bCharcoal) { return false; }
		if (IsBankDoor(Body)) { return true; }
		Top = BankLayer(*Top, true, FindCell);
	}
	return false;
}

static bool MatchesConnectedStone(const FAcEnvCell& Cell, bool bOchre,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	using namespace AcDarkChamber;
	if (!IsBankedShape(Cell.ShapeKey) || Cell.Patches.IsEmpty()) { return ConnectedStone(Cell, bOchre); }
	bool bLanding = true;
	bool bCap = true;
	bool bRampSide = IsBankRamp(Cell);
	bool bFloor = false;
	bool bRoof = false;
	for (const FAcEnvCellPatch& Patch : Cell.Patches)
	{
		if (!Cell.Surfaces.IsValidIndex(Patch.Slot) || Patch.Outline.Num() < 3) { return false; }
		const uint32 Finish = Cell.Surfaces[Patch.Slot];
		bFloor |= Patch.Normal.Z > .5;
		bRoof |= Patch.Normal.Z < -.5;
		bLanding &= Finish == (Patch.Normal.Z > .5 ? FloorSurface : 0x0800024Bu);
		bCap &= Patch.Normal.Z < .01 && Finish == (bOchre ? 0x0800024Fu : 0x080003FCu);
		bRampSide &= Patch.Normal.Z > .5 ? Finish == OchreFloor :
			FMath::Abs(Patch.Normal.Z) < .01 && (Finish == OchreWall || Finish == 0x080004F7u);
	}
	if (bCap && bRoof)
	{
		const FAcEnvCell* Body = BankLayer(Cell, false, FindCell);
		return Body && ConnectedStone(*Body, bOchre) && Body->Surfaces.Contains(bOchre ? OchreFloor : FloorSurface);
	}
	if (bFloor && (bLanding || bRampSide))
	{
		if (const FAcEnvCell* Top = BankLayer(Cell, true, FindCell); Top && HasBankFinish(*Top, true) &&
			(Top->Surfaces.Contains(OchreRoof) || Top->Surfaces.Contains(OchreUpperWall)))
		{
			return bOchre;
		}
	}
	if (!bOchre && Cell.Surfaces.Contains(0x0800024Bu))
	{
		if (HasIronBank(Cell)) { return HasIronBankSupport(Cell, FindCell); }
		if (IsBankLining(Cell))
		{
			for (const FAcEnvCellPortal& Link : Cell.Portals)
			{
				const FAcEnvCell* Body = FindCell(Link.OtherCell);
				if (Body && Body->AcPos.Equals(Cell.AcPos, .002) && HasIronBank(*Body) &&
					HasIronBankSupport(*Body, FindCell)) { return true; }
			}
		}
	}
	return ConnectedStone(Cell, bOchre);
}

// A landing and the face of the drop can be in diagonally adjacent
// cells with only air joining them. Match the actual patch edges in room
// space. Both faces must extend behind the other, excluding inside corners.
static TArray<AcDarkChamber::FLedge> FindBankLedges(TConstArrayView<uint16> Members,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell, const FAcEnvCell& Root)
{
	struct FEdge
	{
		FVector Center = FVector::ZeroVector;
		FVector Normal = FVector::ZeroVector;
		FVector Inside = FVector::ZeroVector;
		FVector Half = FVector::ZeroVector;
	};
	TMultiMap<FIntVector, FEdge> Walls;
	TArray<FEdge> Flats;
	for (const uint16 Id : Members)
	{
		const FAcEnvCell& Part = *FindCell(Id);
		const FTransform Frame = BankFrame(Part, Root);
		for (const FAcEnvCellPatch& Patch : Part.Patches)
		{
			const double Rise = FMath::Abs(Patch.Normal.Z);
			if (Rise > .001 && Rise < .999) { continue; }
			const FVector Normal = Frame.TransformVectorNoScale(Patch.Normal * FVector(1., -1., 1.));
			const TArray<FVector> Points = AcDarkChamber::BankOutline(Patch);
			FVector Center = FVector::ZeroVector;
			for (const FVector& Point : Points) { Center += Point; }
			Center = Frame.TransformPosition(Center / Points.Num());
			for (int32 I = 0; I < Points.Num(); ++I)
			{
				const FVector A = Frame.TransformPosition(Points[I]);
				const FVector B = Frame.TransformPosition(Points[(I + 1) % Points.Num()]);
				if (FMath::Abs(A.Z - B.Z) > .1 || FVector::DistSquared(A, B) < 200. * 200.) { continue; }
				// Quantize only the lookup. The roll tests the actual edge
				// to a millimetre, including on slightly pitched soffits.
				const FVector Mid = (A + B) * .5;
				const FEdge Edge{Mid, Normal, Center - Mid, (B - A) * .5};
				if (Rise > .999) { Flats.Add(Edge); }
				else { Walls.Add(FIntVector(Mid.GridSnap(1.)), Edge); }
			}
		}
	}
	TArray<AcDarkChamber::FLedge> Ledges;
	for (const FEdge& Flat : Flats)
	{
		const FIntVector Key(Flat.Center.GridSnap(1.));
		for (auto It = Walls.CreateConstKeyIterator(Key); It; ++It)
		{
			const FEdge& Wall = It.Value();
			if (!Wall.Center.Equals(Flat.Center, .05)) { continue; }
			if (!Wall.Half.Equals(Flat.Half, .1) && !Wall.Half.Equals(-Flat.Half, .1)) { continue; }
			if (FVector::DotProduct(Wall.Normal, Flat.Inside) >= -1. ||
				FVector::DotProduct(Flat.Normal, Wall.Inside) >= -1.) { continue; }
			// Taper only at a real end. A straight run may continue
			// through several rotated tiles, in any discovery order.
			AcDarkChamber::FLedge Run{Flat.Center, Wall.Normal, Flat.Half.Size(), Flat.Normal.Z < 0.};
			const FVector Tangent = FVector::CrossProduct(Run.Outward, FVector::UpVector);
			for (int32 I = 0; I < Ledges.Num();)
			{
				const AcDarkChamber::FLedge& Other = Ledges[I];
				const FVector Delta = Other.Center - Run.Center;
				const double Sign = FMath::Sign(FVector::DotProduct(Delta, Tangent));
				if (Other.bCeiling == Run.bCeiling && Other.Outward.Equals(Run.Outward, .001) &&
					Delta.Equals(Tangent * Sign * (Run.HalfWidth + Other.HalfWidth), .1))
				{
					Run.Center += Tangent * Sign * Other.HalfWidth;
					Run.HalfWidth += Other.HalfWidth;
					Ledges.RemoveAtSwap(I);
					I = 0;
				}
				else { ++I; }
			}
			Ledges.Add(Run);
			break;
		}
	}
	return Ledges;
}

// Irregular footprints can have a diagonal end, a missing storey or a
// different lining on the far side of a return. Traverse only the faces
// we own. A portal into another finish is a fixed boundary, never a cap.
bool AcDarkChamber::FChamberSurvey::MeasureConnectedRoom(const FAcEnvCell& Cell,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell, FTile& OutTile)
{
	const bool bOchre = MatchesConnectedStone(Cell, true, FindCell);
	if (!bOchre && !MatchesConnectedStone(Cell, false, FindCell)) { return false; }
	uint16 Index = 0;
	if (!BankIndex(Cell, FindCell, Index)) { return false; }
	if (const FTile* Known = ConnectedTiles.Find(Index))
	{
		OutTile = *Known;
		return true;
	}
	if (CheckedConnections.Contains(Index)) { return false; }
	TArray<uint16> Members{Index};
	bool bFloor = false;
	bool bCut = false;
	bool bUpperCourse = true;
	bool bIron = false;
	bool bPlainWall = false;
	for (int32 Next = 0; Next < Members.Num(); ++Next)
	{
		const FAcEnvCell& Part = *FindCell(Members[Next]);
		bIron |= !bOchre && HasIronBank(Part);
		bCut |= IsCutBay(Part.ShapeKey >> 16);
		for (const FAcEnvCellPatch& Patch : Part.Patches)
		{
			bFloor |= Patch.Normal.Z > .5 && Part.Surfaces[Patch.Slot] == (bOchre ? OchreFloor : FloorSurface);
			const uint32 Finish = Part.Surfaces[Patch.Slot];
			bPlainWall |= Finish == 0x0800017Bu;
			bUpperCourse &= Finish == (bOchre ? OchreRoof : 0x0800017Cu) ||
				Finish == (bOchre ? OchreUpperWall : 0x0800018Au);
		}
		for (const FAcEnvCellPortal& Link : Part.Portals)
		{
			const FAcEnvCell* Other = FindCell(Link.OtherCell);
			if (!Other || !Link.bHasBounds) { return false; }
			// Work across a cut bay and its vertical returns, stopping at
			// the mouth. A split gate must not annex the adjoining hall.
			if ((IsCutBay(Part.ShapeKey >> 16) || IsCutBay(Other->ShapeKey >> 16) ||
				IsSlantedPassage(Part.ShapeKey >> 16) || IsSlantedPassage(Other->ShapeKey >> 16)) &&
				FVector::DistSquared2D(Part.AcPos, Other->AcPos) > .0001) { continue; }
			if (!MatchesConnectedStone(*Other, bOchre, FindCell) && !IsOpenStorey(*Other)) { continue; }
			if (!HasBankReturn(Part, Members[Next], Link, *Other) &&
				!HasDeckReturn(Part, Members[Next], Link, *Other)) { return false; }
			if (MeetsBankDoor(Part, *Other)) { continue; }
			Members.AddUnique(Link.OtherCell);
			if (Members.Num() > 512) { return false; }
		}
	}
	Members.RemoveAll([&](uint16 Id) { return IsOpenStorey(*FindCell(Id)); });
	for (const uint16 Id : Members) { CheckedConnections.Add(Id); }
	if ((!bFloor && !bCut && !bUpperCourse) || ExistingBankFit(Members, FindCell, bOchre) ||
		HasFittedChamber(Members, FindCell)) { return false; }

	Members.Sort();
	const FAcEnvCell& Root = *FindCell(Members[0]);
	TArray<FPanel> Edges;
	TArray<FVector> Doors;
	TArray<FVector> Caps;
	TArray<FBox> KeepClear;
	FTile Existing;
	for (const uint16 Id : Members)
	{
		const FAcEnvCell& Part = *FindCell(Id);
		const FTransform Frame = BankFrame(Part, Root);
		if (!AcChamberFit::FitsConnectorFrame(Root, Frame, Part)) { return false; }
		if (MeasureShaftHall(Part, FindCell, Existing) || MeasureFlatRoom(Part, FindCell, Existing) ||
			MeasureBankedRoom(Part, FindCell, Existing)) { return false; }
		AddBankEdges(Part, Frame, Edges, true);
		// The ten-metre cap sits directly on the return to the room
		// below. Pinning that portal also flattens its entire underside.
		if (Part.ShapeKey == 0x00CA0000 && Part.Portals.Num() == 1)
		{
			Caps.Add(Frame.GetTranslation());
		}
		for (const FAcEnvCellPatch& Patch : Part.Patches)
		{
			if (Patch.Normal.Z < .5) { continue; }
			FBox Walk(ForceInit);
			for (const FVector& Corner : AcDarkChamber::BankOutline(Patch)) { Walk += Frame.TransformPosition(Corner); }
			Walk.Max.Z += 300.;
			KeepClear.Add(Walk);
		}
		for (const FAcEnvCellPortal& Link : Part.Portals)
		{
			if (Members.Contains(Link.OtherCell) || IsOpenStorey(*FindCell(Link.OtherCell))) { continue; }
			FBox Opening(ForceInit);
			Opening += Frame.TransformPosition(Link.Min * FVector(100., -100., 100.));
			Opening += Frame.TransformPosition(Link.Max * FVector(100., -100., 100.));
			KeepClear.Add(Opening);
			if (Link.Max.Z - Link.Min.Z < 2.) { continue; }
			const FVector Center = (Link.Min + Link.Max) * FVector(50., -50., 0.) + FVector(0., 0., Link.Min.Z * 100.);
			Doors.AddUnique(Frame.TransformPosition(Center).GridSnap(1.));
		}
	}
	// Include the falloff onto the walls. Leave low bays, raised walks
	// and openings into a different lining on the original profile.
	Caps.RemoveAll([&KeepClear](const FVector& Cap)
	{
		const FVector Reach(700., 700., 200.);
		const FBox Bounds(Cap - Reach, Cap + Reach);
		return KeepClear.ContainsByPredicate([&](const FBox& Area) { return Bounds.Intersect(Area); });
	});
	const TArray<FLedge> Ledges = FindBankLedges(Members, FindCell, Root);
	const TArray<FWalkFold> Folds = FindWalkFolds(Members, FindCell, Root);
	for (const uint16 Id : Members)
	{
		FTile& Tile = ConnectedTiles.Add(Id);
		const FAcEnvCell& Part = *FindCell(Id);
		SetBankTile(Tile, BankFrame(Part, Root), bOchre, true, Edges, Doors, Folds);
		// Carry one finish across a continuous ceiling. A single
		// mineral jamb in a plain room cannot recolour its roof.
		Tile.bIronBank = bIron && (HasIronBank(Part) || (!bPlainWall && IsIronCrown(Part)));
		if (Tile.bIronBank && IsBankDoor(Part))
		{
			// Only feather the jamb against a different wall course. Two
			// neighbouring iron bays should still read as one deposit.
			for (const FAcEnvCellPortal& Link : Part.Portals)
			{
				if (!Members.Contains(Link.OtherCell)) { continue; }
				const FAcEnvCell& Other = *FindCell(Link.OtherCell);
				if (Other.Patches.ContainsByPredicate([&Other](const FAcEnvCellPatch& Patch)
				{
					const uint32 Finish = Other.Surfaces[Patch.Slot];
					return Finish == 0x0800017Bu || Finish == 0x0800018Au;
				}))
				{
					Tile.CharcoalJoins.Emplace(Link.Min, Link.Max);
				}
			}
		}
		for (const FVector& Cap : Caps)
		{
			if (FVector::Dist2D(Tile.Frame.GetTranslation(), Cap) < 1800.) { Tile.LowerLids.Add(Cap); }
		}
		for (const FLedge& Ledge : Ledges)
		{
			if (FVector::Dist(Tile.Frame.GetTranslation(), Ledge.Center) < 1100. + Ledge.HalfWidth) { Tile.Ledges.Add(Ledge); }
		}
	}
	FindBankOutcrops(Members, FindCell, ConnectedTiles);
	OutTile = ConnectedTiles.FindChecked(Index);
	return true;
}

static double BankHeight(const FAcEnvCell& Cell, const FVector& Local)
{
	// Measure against each actual tread plane. The same bay can have a
	// negative sill, pitched floor or a second walk at a different level.
	if (IsCutBay(Cell.ShapeKey >> 16))
	{
		double Height = 300.;
		for (const FAcEnvCellPatch& Patch : Cell.Patches)
		{
			if (Patch.Normal.Z < .5) { continue; }
			const FVector Normal = Patch.Normal * FVector(1., -1., 1.);
			Height = FMath::Min(Height, FMath::Abs(FVector::DotProduct(Local, Normal) - 100. * Patch.Distance));
		}
		return Height;
	}
	if (IsBankRamp(Cell)) { return Local.Z + (Local.Y + 500.) * .6; }
	if (IsRaisedCrossing(Cell.ShapeKey >> 16)) { return FMath::Min(Local.Z, 600. - Local.Z); }
	if (Cell.Surfaces.Contains(AcDarkChamber::OchreFloor) || Cell.Surfaces.Contains(AcDarkChamber::FloorSurface))
	{
		return Local.Z;
	}
	return 600.;
}

static double BankMouthDistance(const AcDarkChamber::FTile& Tile, const FVector& Point)
{
	double Distance = 800.;
	for (const FVector& Door : Tile.Exits)
	{
		const FVector Delta = Point - Door;
		const double Rise = FMath::Max(0., Delta.Z - 375.);
		Distance = FMath::Min(Distance, FMath::Max(Delta.Size2D() - 270., Rise));
	}
	return FMath::Max(0., Distance);
}

// Bend the entire volume, not individual faces. Both sides of a fold get
// precisely the same offset at the same point, including across turned tiles.
// The bank can be walked on. Leave the tread exact and keep the rise close.
static FVector BankRelief(const FVector& P, double Height, double Door)
{
	const double Along = P.X * .93 + P.Y * .62;
	const double Drift = FMath::PerlinNoise3D(P / 263.);
	const double Break = FMath::PerlinNoise3D(P / 87.);
	const double Strike = Along + 146. * Drift + 27. * Break;
	const double Rise = P.Z + 58. * Drift + 19. * Break;
	const double Fold = FMath::PerlinNoise2D(FVector2D(Strike / 171., Rise / 101.));
	const double Bed = FMath::Abs(FMath::PerlinNoise2D(FVector2D(Strike / 286., Rise / 48.)));
	const double Ground = .092 * FMath::SmoothStep(0., 300., Height);
	const double Shoulder = .908 * FMath::SmoothStep(301., 594., Height);
	const double Weight = (Ground + Shoulder) * FMath::SmoothStep(0., 183., Door);
	return Weight * FVector(31. * Fold + 21. * Break, 38. * Drift - 17. * Fold, 37. * Break + 48. * Drift - 12. * Bed);
}

// The adjacent lining may use a different profile, or a single face
// opposite two half openings. Pin the entire portal in three dimensions
// without flattening the stone above its lintel or below a raised sill.
static double BankClearance(const FAcEnvCell& Cell, const AcDarkChamber::FTile& Tile, const FVector& Local, double Door)
{
	if (!Tile.bPinnedPortals) { return Door; }
	const FVector Point = Local * FVector(.01, -.01, .01);
	double Squared = 4.;
	for (const FAcEnvCellPortal& Link : Cell.Portals)
	{
		const FVector Closest = Point.ComponentMax(Link.Min).ComponentMin(Link.Max);
		Squared = FMath::Min(Squared, FVector::DistSquared(Point, Closest));
	}
	return FMath::Min(Door, 155. * FMath::Sqrt(Squared));
}

// Run the shelves across the whole ceiling, including the wall tops
// and the rolled edge of a step. Never restart the grain at a cell seam.
static double CapDrop(const AcDarkChamber::FTile& Tile, const FVector& Point)
{
	double Distance = 200.;
	for (const FVector& Cap : Tile.LowerLids)
	{
		const FVector Delta = (Point - Cap).GetAbs();
		const double Beyond = FMath::Max(Delta.X, Delta.Y) - 500.;
		Distance = FMath::Min(Distance, FMath::Max(Beyond, Delta.Z));
	}
	if (Distance >= 200.) { return 0.; }
	const FVector2D Plane(Point.X, Point.Y);
	const double Fault = FMath::PerlinNoise2D(Plane / 338.);
	const double Split = FMath::PerlinNoise2D(Plane / 89.);
	const double Strike = Point.Y - .43 * Point.X + 167. * Fault + 32. * Split;
	const double Bed = FMath::Abs(FMath::Sin(Strike / 142. + .6 * Fault));
	const double Shelf = FMath::SmoothStep(.08, .88, Bed);
	// Cut back into the cap as well as hanging shelves below it.
	// Keep the peaks clear of tall fixtures under the original lid.
	const double Drop = -24. + 42. * Fault + 47. * Shelf + 16. * Split;
	return FMath::Clamp(Drop, -49., 35.) * (1. - FMath::SmoothStep(0., 200., Distance));
}

// Some shafts have a short vertical course between the open soffit and
// the pitched crown. Measure that course from the lower portal and slope.
static FBox ShaftCourse(const FAcEnvCell& Cell)
{
	if (IsCutBay(Cell.ShapeKey >> 16))
	{
		double Spring = UE_BIG_NUMBER;
		for (const FAcEnvCellPatch& Patch : Cell.Patches)
		{
			if (Patch.Normal.Z > -.1 || Patch.Normal.Z < -.99) { continue; }
			for (const FVector& Corner : AcDarkChamber::BankOutline(Patch)) { Spring = FMath::Min(Spring, Corner.Z); }
		}
		for (const FAcEnvCellPortal& Portal : Cell.Portals)
		{
			if (!Portal.bHasBounds || !FMath::IsNearlyEqual(Portal.Min.Z, Portal.Max.Z, .001)) { continue; }
			const double Rise = Spring - Portal.Min.Z * 100.;
			const FVector Span = (Portal.Max - Portal.Min) * 100.;
			if (Rise < 50. || Rise > 130. || FMath::Min(Span.X, Span.Y) < 5. * Rise) { continue; }
			return FBox(FVector(Portal.Min.X, -Portal.Max.Y, Portal.Min.Z) * 100.,
				FVector(Portal.Max.X * 100., -Portal.Min.Y * 100., Spring));
		}
	}
	return FBox(ForceInit);
}

static FProcMeshVertex BankVertex(const FAcEnvCell& Cell, const AcDarkChamber::FTile& Tile, const FVector& Local,
	const FVector& Host, TConstArrayView<FTransform> Openings, const AcVaultedChamber::FShaftProfile& Shaft)
{
	const FTransform& Frame = Tile.Frame;
	const FVector P = Frame.TransformPosition(Local);
	const double Height = BankHeight(Cell, Local);
	const double Door = BankMouthDistance(Tile, P);
	const double Clearance = BankClearance(Cell, Tile, Local, Door);
	const FVector BaseRelief = BankRelief(P, Height, Clearance);
	FVector Offset = BaseRelief;
	FVector Normal = Host;
	if (Height > 1.)
	{
		const auto Bent = [&](const FVector& Axis)
		{
			const FVector Step = Frame.TransformVectorNoScale(Axis) * 8.;
			const FVector Ahead = BankRelief(P + Step, Height, Clearance);
			const FVector Behind = BankRelief(P - Step, Height, Clearance);
			return Axis + Frame.InverseTransformVectorNoScale(Ahead - Behind) / 16.;
		};
		const FVector Along = AcEnvCellPatch::Along(Host);
		const FVector Up = FVector::CrossProduct(Host, Along);
		Normal = FVector::CrossProduct(Bent(Along), Bent(Up)).GetSafeNormal();
	}
	const bool bWalk = Host.Z > .5 && Height < 1.;
	const bool bRamp = IsBankRamp(Cell);
	double Edge = Tile.BankFootDistance(P);
	const double Shoulder = Tile.BlendWalkFolds(P, Normal, Edge, Host.Z > .5 || bRamp);
	// Both landings start with the same wear as the flat floor. Fade
	// back into the distinctive ramp stone over an uneven distance.
	const double RampWeight = bRamp ? FMath::SmoothStep(0., 178. + 76. * FMath::PerlinNoise3D(P / 134.),
		500. - FMath::Abs(Local.Y)) : 0.;
	Edge = FMath::Lerp(Edge, FMath::Min(180., Edge), RampWeight);
	double Course = bWalk ? 112. + .36 * Edge : 112. - 80. * FMath::SmoothStep(0., 46., Height);
	// Green 18..32 stays inside the bank profile, below the tread range.
	if (Course == 32.) { Course -= 14. * Shoulder; }
	if (!Tile.Ledges.IsEmpty()) { Tile.RollBankLedge(P, Host, Offset, Normal, Edge, Course); }
	const double Drop = CapDrop(Tile, P);
	if (!FMath::IsNearlyZero(Drop))
	{
		Offset.Z -= Drop;
		// Transform the existing normal by the inverse transpose of
		// the vertical displacement, preserving the bend at a lip.
		const auto Slope = [&](const FVector& Axis)
		{
			return (CapDrop(Tile, P + Axis * 8.) - CapDrop(Tile, P - Axis * 8.)) / 16.;
		};
		const FVector Gradient(Slope(FVector::XAxisVector), Slope(FVector::YAxisVector), Slope(FVector::UpVector));
		Normal = ((1. - Gradient.Z) * Normal + Normal.Z * Frame.InverseTransformVectorNoScale(Gradient)).GetSafeNormal();
	}
	// Blue measures traffic on ochre walks and distance into the mineral
	// band on iron banks. Measure before sculpting so the seam stays pinned.
	double Blue = Tile.IsOchre() ? FMath::Lerp(174. - 126. * FMath::SmoothStep(0., 280., Edge), 30., RampWeight) : 255.;
	for (const FBox& Join : Tile.CharcoalJoins)
	{
		const FVector Point = Local * FVector(.01, -.01, .01);
		Blue = FMath::Min(Blue, 255. * FMath::Sqrt(Join.ComputeSquaredDistanceToPoint(Point)) / 2.35);
	}
	FProcMeshVertex Vertex;
	Vertex.Position = Local + Frame.InverseTransformVectorNoScale(Offset);
	// The passage bends its square rim into an arch. Apply that same
	// displacement on this side, fading back to the original profile
	// within the shortest (50 cm) throat before the next return.
	for (const FTransform& Chart : Openings)
	{
		const FVector Point = Chart.TransformPosition(Local);
		const double Outside = FMath::Max(FMath::Abs(Point.X) - 500. / 3., Point.Z - 300.);
		if (Point.Z <= 0. || Outside >= 90. || FMath::Abs(Point.Y) >= 50.) { continue; }
		const double Weight = (1. - FMath::SmoothStep(0., 50., FMath::Abs(Point.Y))) *
			(1. - FMath::SmoothStep(0., 90., Outside));
		const FVector Arch = Chart.InverseTransformVectorNoScale(AcNarrowPassage::ChamberOffset(Point));
		Vertex.Position = FMath::Lerp(Vertex.Position, Local + Arch, Weight);
	}
	FVector Projection = P;
	Shaft.Shape(Frame, Local, Vertex.Position, Normal, Projection);
	if (!Tile.ThinWalls.IsEmpty())
	{
		// Enforce thin-wall clearance after RollBankLedge, CapDrop, doorway
		// arching and shaft shaping so sloped walls never cross the partition.
		const double Pin = FMath::SmoothStep(0., 12., Height) * FMath::SmoothStep(0., 25., Clearance);
		const FVector Total = Frame.TransformVectorNoScale(Vertex.Position - Local);
		const FVector Lifted = AcDarkChamber::ApplyThinWalls(P, Tile, Total, Pin);
		if (!Lifted.Equals(Total, UE_KINDA_SMALL_NUMBER))
		{
			Vertex.Position = Local + Frame.InverseTransformVectorNoScale(Lifted);
			const FVector Extra = Total - BaseRelief + FVector::UpVector * Drop;
			const auto SamplePush = [&](const FVector& Q)
			{
				FVector Sample = BankRelief(Q, Height, Clearance) + Extra;
				Sample.Z -= CapDrop(Tile, Q);
				return AcDarkChamber::ApplyThinWalls(Q, Tile, Sample, Pin) - Sample;
			};
			const FVector Along = AcEnvCellPatch::Along(Normal);
			const FVector Up = FVector::CrossProduct(Normal, Along);
			const auto Tilt = [&](const FVector& Axis)
			{
				const FVector Step = Frame.TransformVectorNoScale(Axis) * 8.;
				return Axis + Frame.InverseTransformVectorNoScale(SamplePush(P + Step) - SamplePush(P - Step)) / 16.;
			};
			Normal = FVector::CrossProduct(Tilt(Along), Tilt(Up)).GetSafeNormal();
		}
	}
	Vertex.Normal = Normal;
	Vertex.Tangent = FProcMeshTangent(AcEnvCellPatch::Along(Normal), false);
	// Keep the projection on its original face. Blending the wall flag
	// would project the horizontal chart up a vertical return.
	const bool bWall = !Shaft.CourseBounds.IsValid && !Shaft.Throat.IsValid && FMath::Abs(Host.Z) < .5;
	Vertex.Color = FColor(bWall ? 255 : 0, FMath::RoundToInt(Course),
		FMath::RoundToInt(Blue),
		FMath::RoundToInt(255. * AcDarkChamber::BankGrain(P, Course >= 112. ? 0. : Height)));
	Vertex.UV0 = FVector2D(.92388 * Projection.X - .38268 * Projection.Y, .38268 * Projection.X + .92388 * Projection.Y) / 100.;
	// Keep the worn lane at the threshold, but expose stone before the
	// drop. The floor opening can be off center or have several entries.
	double WearDistance = Door;
	if (bWalk && IsCutBay(Cell.ShapeKey >> 16))
	{
		const FVector Point = Local * FVector(.01, -.01, .01);
		for (const FAcEnvCellPortal& Portal : Cell.Portals)
		{
			if (!Portal.bHasBounds || FMath::Abs(Portal.Max.Z - Point.Z) > .002 ||
				FMath::Abs(Portal.Min.Z - Point.Z) > .002) { continue; }
			const FVector Closest = Point.ComponentMax(Portal.Min).ComponentMin(Portal.Max);
			const double Lip = 1. - FMath::SmoothStep(0., 2., FVector::Dist2D(Point, Closest));
			WearDistance = FMath::Max(WearDistance, 250. * Lip);
		}
	}
	Vertex.UV1 = FVector2D(P.Z / 100., FMath::Min(300., WearDistance) / 100.);
	return Vertex;
}

TArray<FProcMeshSection> AcDarkChamber::BuildBankedRoom(const FAcEnvCell& Cell, const FTile& Tile,
	TConstArrayView<FTransform> Openings)
{
	TArray<FVector> Rim;
	for (const FTransform& Chart : Openings) { AcNarrowPassage::AppendChamberRim(Chart, Rim); }
	AcVaultedChamber::FShaftProfile Shaft;
	Shaft.CourseBounds = ShaftCourse(Cell);
	Shaft.Fit(Cell, Rim);
	TArray<FProcMeshSection> Levels;
	Levels.SetNum(3);
	for (int32 Index = 0; Index < Cell.Patches.Num(); ++Index)
	{
		const FAcEnvCellPatch& Patch = Cell.Patches[Index];
		const FBankOutcrop* Rock = Tile.Outcrops.FindByPredicate([Index](const FBankOutcrop& Part)
		{
			return Part.PatchIndex == Index;
		});
		const FVector Normal = Patch.Normal * FVector(1., -1., 1.);
		const double Spacing = Rock ? 16. : Normal.Z > .99 ? 46. : Normal.Z > .5 ? 29. : 22.;
		AcExcavatedPassageMesh::AddChamberPanel(Levels, BankOutline(Patch), Spacing, 21.,
			[&](const FVector& Local)
			{
				FProcMeshVertex Vertex = BankVertex(Cell, Tile, Local, Normal, Openings, Shaft);
				if (Rock) { ShapeBankOutcrop(*Rock, Tile.Frame, Local, Vertex); }
				return Vertex;
			}, Rim);
	}
	return Levels;
}

// One light per column, anchored on a real face. Include the opposite
// layer and both halves of the throat in the retail fixture check.
// The light service only assigns dungeon rules on enclosed cells. A
// surface entrance still contributes its props and lamps to the column.
static bool IsSurfaceEntrance(const FAcEnvCell& Cell)
{
	bool bOutside = false;
	return Cell.TryGetSeenOutside(bOutside) && bOutside;
}

static const FAcEnvCellPatch* BankSeat(const FAcEnvCell& Cell, bool bCeiling, FVector& OutCenter)
{
	const FAcEnvCellPatch* Best = nullptr;
	double BestArea = 0.;
	for (const FAcEnvCellPatch& Patch : Cell.Patches)
	{
		// Over the middle lane the whole lid follows the ramp. The
		// curved side returns still need their flat central panel.
		const bool bGradeLid = Cell.ShapeKey == 0x04200000 && Cell.Patches.Num() == 1;
		if (bCeiling ? Patch.Normal.Z > (bGradeLid ? -.8 : -.99) : FMath::Abs(Patch.Normal.Z) > .01) { continue; }
		const TArray<FVector> Points = AcDarkChamber::BankOutline(Patch);
		FVector Center = FVector::ZeroVector;
		double Area = 0.;
		for (int32 I = 0; I < Points.Num(); ++I)
		{
			Center += Points[I];
			Area += FVector::CrossProduct(Points[I] - Points[0], Points[(I + 1) % Points.Num()] - Points[0]).Size();
		}
		Center /= Points.Num();
		if (Area > BestArea && (bCeiling || (Area > 130000. && Center.Z >= 325.)))
		{
			BestArea = Area;
			Best = &Patch;
			OutCenter = Center;
		}
	}
	return Best;
}

// The ceiling over a descending bay is high enough for its pool to
// miss the walk. Put the column's mineral across the grade, with the
// outer banks lit from their lower wall instead. A two-wide run has
// no middle panel, so use the inner half of its right lane.
static bool IsGradeSeat(const FAcEnvCell& Ramp, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	if (Ramp.ShapeKey == 0x041D0000) { return true; }
	if (Ramp.ShapeKey != 0x041F0000) { return false; }
	for (const FAcEnvCellPortal& Link : Ramp.Portals)
	{
		if (const FAcEnvCell* Next = FindCell(Link.OtherCell); Next && Next->ShapeKey == 0x041D0000) { return false; }
	}
	return true;
}

// Share a stable choice even when the light survey visits the ceiling first.
// At the head of a shaft the open well separates the walks. Give the lid
// its own pool opposite the wall vein, retaining the same retail light reach.
static bool FitConnectedPocket(const FAcEnvCell& Cell, const AcDarkChamber::FTile& Tile,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell, uint16 Index, FTransform& OutMount,
	bool& bOutCeiling, TArray<uint16>& OutMembers)
{
	TArray<uint16> Column{Index};
	double Bottom = Cell.AcPos.Z;
	for (int32 Next = 0; Next < Column.Num(); ++Next)
	{
		const FAcEnvCell& Part = *FindCell(Column[Next]);
		Bottom = FMath::Min(Bottom, Part.AcPos.Z);
		for (const FAcEnvCellPortal& Portal : Part.Portals)
		{
			const FAcEnvCell* Other = FindCell(Portal.OtherCell);
			if (!Other || FVector::DistSquared2D(Other->AcPos, Cell.AcPos) >= .0001) { continue; }
			// A shaft landing shades the storey below. Keep only its own
			// wall, sloped lid and collar together for retail light checks.
			if (((Part.ShapeKey >> 16) == 0x585 || (Other->ShapeKey >> 16) == 0x585) &&
				!FMath::IsNearlyEqual(Part.AcPos.Z, Other->AcPos.Z, .01)) { continue; }
			if (MatchesConnectedStone(*Other, Tile.IsOchre(), FindCell))
			{
				Column.AddUnique(Portal.OtherCell);
			}
		}
	}
	const bool bCrossing = Column.ContainsByPredicate([&](uint16 Id) { return IsRaisedCrossing(FindCell(Id)->ShapeKey >> 16); });
	const auto Level = [Bottom, bCrossing](const FAcEnvCell& Part)
	{
		if (bCrossing && Part.AcPos.Z < Bottom + .01)
		{
			const bool bDeck = Part.Patches.ContainsByPredicate([](const FAcEnvCellPatch& Face)
			{
				return Face.Normal.Z > .999 && FMath::IsNearlyEqual(Face.Distance, 6., .002);
			});
			if (!bDeck) { return int64(-1); }
		}
		return FMath::FloorToInt((Part.AcPos.Z - Bottom + .01) / 12.);
	};
	Column.RemoveAll([&](uint16 Id) { return Level(*FindCell(Id)) != Level(Cell); });
	Column.Sort();
	using AcVaultedChamber::IsShaftLid;
	if (IsShaftLid(Cell))
	{
		Column.RemoveSingle(Index);
		Column.Add(Index);
	}
	const double Phase = Cell.AcPos.X * .243 + Cell.AcPos.Y * .568;
	const bool bPreferWall = FMath::Sin(Phase) < .33;
	double Best = 0.;
	const FAcEnvCell* Owner = nullptr;
	FVector Seat = FVector::ZeroVector;
	FVector Inward = FVector::ZeroVector;
	double Width = 0.;
	bool bGrade = false;
	for (const uint16 Id : Column)
	{
		const FAcEnvCell& Part = *FindCell(Id);
		if (IsSurfaceEntrance(Part)) { continue; }
		const bool bLid = IsShaftLid(Part);
		if (bLid && Id != Index) { continue; }
		const FVector WallSeat = Seat;
		const FVector WallDirection = AcVaultedChamber::ShaftWallDirection(Part);
		if (bLid) { Best = 0.; }
		const bool bRamp = IsBankRamp(Part);
		const bool bAcross = bRamp && IsGradeSeat(Part, FindCell);
		for (const FAcEnvCellPatch& Patch : Part.Patches)
		{
			if (bLid && Patch.Normal.Z > -.5) { continue; }
			const TArray<FVector> Points = AcDarkChamber::BankOutline(Patch);
			FVector Center = FVector::ZeroVector;
			for (const FVector& Point : Points) { Center += Point; }
			Center /= Points.Num();
			// Distance to the nearest edge limits the size of the exposed
			// vein, particularly on clipped corners and beside a doorway.
			double Radius = 300.;
			for (int32 I = 0; I < Points.Num(); ++I)
			{
				const FVector Edge = (Points[(I + 1) % Points.Num()] - Points[I]).GetSafeNormal();
				Radius = FMath::Min(Radius, FVector::CrossProduct(Edge, Center - Points[I]).Size());
			}
			if (Radius < 54.) { continue; }
			const bool bWall = FMath::Abs(Patch.Normal.Z) < .5;
			const bool bFloor = Patch.Normal.Z > .5;
			const bool bOnGrade = bAcross && Patch.Normal.Z > .8 && FMath::Abs(Patch.Normal.X) < .01;
			const bool bOnBank = bRamp && !bAcross && bWall && Points.Num() == 4;
			const double Score = bLid ? FVector::Dist2D(Center, WallSeat) + .25 * Radius :
				Radius + (bWall == bPreferWall ? 110. : 0.) + (bFloor ? 0. : 420.) +
				(bOnGrade || bOnBank ? 900. : 0.) + (bWall ? FVector::DotProduct(WallDirection, Center) : 0.);
			if (Score <= Best) { continue; }
			Best = Score;
			Owner = &Part;
			bGrade = bOnGrade;
			Inward = Patch.Normal * FVector(1., -1., 1.);
			Seat = Center;
			if (bGrade)
			{
				Seat.X -= 72.;
				Seat.Y += 110. * FMath::Sin(Phase);
				Seat.Z -= BankHeight(Part, Seat);
			}
			else if (bOnBank)
			{
				const double Shift = 156. * FMath::Sin(Phase);
				Seat.Y += Shift;
				Seat.Z -= .6 * Shift;
			}
			Width = FMath::Min(Radius / 84., bFloor ? 1.35 : bWall ? 1.69 : 2.35);
		}
	}
	if (Owner != &Cell) { return false; }
	for (const uint16 Id : Column)
	{
		if (Id != Index) { OutMembers.AddUnique(Id); }
		// A ceiling can change stone at the top of a torch-lit bay.
		// Count the lamps just below that open return, even though the
		// lower course belongs to another kit. Never cross a side door.
		const FAcEnvCell& Part = *FindCell(Id);
		for (const FAcEnvCellPortal& Link : Part.Portals)
		{
			if (!Link.bHasBounds || Link.OtherCell == Index || Column.Contains(Link.OtherCell) ||
				!FMath::IsNearlyZero(Link.Min.Z, .002) || !FMath::IsNearlyZero(Link.Max.Z, .002)) { continue; }
			const FAcEnvCell* Below = FindCell(Link.OtherCell);
			if (Below && !Below->Patches.IsEmpty() && !IsRaisedCrossing(Below->ShapeKey >> 16) &&
				Below->AcPos.Equals(Part.AcPos - FVector(0., 0., 6.), .002) &&
				!MatchesConnectedStone(*Below, Tile.IsOchre(), FindCell) && HasBankReturn(Part, Id, Link, *Below))
			{
				OutMembers.AddUnique(Link.OtherCell);
			}
		}
	}
	bOutCeiling = Inward.Z < -.5;
	FVector Strike = FMath::Abs(Inward.Z) > .999 ? FVector(1., .82 * FMath::Cos(Phase * 2.), 0.) :
		FVector::CrossProduct(Inward, FVector::UpVector);
	if (bGrade) { Strike = FVector::XAxisVector; }
	// The shaft shelf shades the walk five metres below the crown.
	// Use the tall-well light profile but size the fracture for its panel.
	double VeinScale = 1.;
	// An enclosed cap above a surface entrance has no lower bank light.
	const bool bOverEntrance = bOutCeiling && Cell.AcPos.Z >= Bottom + 5.99 &&
		Column.ContainsByPredicate([&](uint16 Id) { return IsSurfaceEntrance(*FindCell(Id)); });
	if (IsShaftLid(Cell) || bOverEntrance)
	{
		VeinScale = FMath::Min(.8, Width * .55);
		Width = 2.62;
	}
	if (bOutCeiling && Cell.ShapeKey == 0x00CA0000 && Cell.Portals.Num() == 1)
	{
		AcVaultedChamber::FitCapVein(Tile.Frame, Seat, Strike, VeinScale);
	}
	const FRotator Turn = FRotationMatrix::MakeFromXY(Strike, Inward).Rotator();
	const FVector Point = Tile.Frame.TransformPosition(Seat);
	const double Clearance = BankClearance(Cell, Tile, Seat, BankMouthDistance(Tile, Point));
	FVector Offset = BankRelief(Point, BankHeight(Cell, Seat), Clearance);
	Offset.Z -= CapDrop(Tile, Point);
	OutMount = FTransform(Turn, Seat + Tile.Frame.InverseTransformVectorNoScale(Offset), FVector(Width, 1., VeinScale));
	return true;
}

bool AcDarkChamber::FitBankedPocket(const FAcEnvCell& Cell, const FTile& Tile,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell, FTransform& OutMount, bool& bOutCeiling, TArray<uint16>& OutMembers)
{
	const FAcEnvCell* Body = nullptr;
	const FAcEnvCell* Cap = nullptr;
	TArray<uint16, TInlineAllocator<6>> Column;
	uint16 Index = 0;
	if (!BankIndex(Cell, FindCell, Index)) { return false; }
	if (Tile.bPinnedPortals) { return FitConnectedPocket(Cell, Tile, FindCell, Index, OutMount, bOutCeiling, OutMembers); }
	Column.Add(Index);
	for (int32 I = 0; I < Column.Num(); ++I)
	{
		const FAcEnvCell& Layer = *FindCell(Column[I]);
		if (Layer.Surfaces.Contains(Tile.IsOchre() ? OchreRoof : 0x0800017Cu)) { Cap = &Layer; }
		if (Layer.Portals.Num() > 2 && Layer.Surfaces.Contains(Tile.IsOchre() ? OchreFloor : FloorSurface)) { Body = &Layer; }
		for (const FAcEnvCellPortal& Link : Layer.Portals)
		{
			const FAcEnvCell* Other = FindCell(Link.OtherCell);
			if (Other && FVector::DistSquared2D(Other->AcPos, Cell.AcPos) < .0001 && HasBankFinish(*Other, Tile.IsOchre()))
			{
				Column.AddUnique(Link.OtherCell);
			}
		}
	}
	if (!Body || !Cap) { return FitConnectedPocket(Cell, Tile, FindCell, Index, OutMount, bOutCeiling, OutMembers); }
	if (&Cell != Body && &Cell != Cap) { return false; }
	const double Phase = Body->AcPos.X * .243 + Body->AcPos.Y * .568;
	const bool bTall = Cap->AcPos.Z - Body->AcPos.Z > 10.;
	FVector Seat = FVector::ZeroVector;
	const FAcEnvCellPatch* Wall = IsSurfaceEntrance(*Body) ? nullptr : BankSeat(*Body, false, Seat);
	// In deep wells keep a separate grazing light below the crown.
	const bool bBoth = bTall && Wall;
	// Graze more of the mineral band from the wall. Both halves of the
	// column must make the same choice, even on a plain charcoal cap.
	const bool bPreferCrown = !Tile.IsOchre() && HasIronBank(*Body)
		? FMath::Cos(Phase) > .6 : FMath::Sin(Phase) > .41;
	const bool bOverhead = !Wall || (!bBoth && bPreferCrown && !IsSurfaceEntrance(*Cap));
	bOutCeiling = &Cell == Cap;
	if (!bBoth && bOutCeiling != bOverhead) { return false; }
	const FAcEnvCellPatch* Face = bOutCeiling ? BankSeat(Cell, true, Seat) : Wall;
	if (!Face) { return false; }
	FRotator Turn = FRotator::ZeroRotator;
	double Width = 1.73;
	if (bOutCeiling)
	{
		if (Face->Normal.Z > -.99)
		{
			const FVector Inward = Face->Normal * FVector(1., -1., 1.);
			Turn = FRotationMatrix::MakeFromXY(FVector::XAxisVector, Inward).Rotator();
		}
		else
		{
			Turn = FRotator(0., 65. * FMath::Cos(Phase), 90.);
		}
		Width = bTall || IsBankRamp(*Body) || IsSurfaceEntrance(*Body) ? 2.62 : 2.36;
	}
	else
	{
		const FVector Inward = Face->Normal * FVector(1., -1., 1.);
		Turn = FVector::CrossProduct(Inward, FVector::UpVector).Rotation();
		Seat.Z += 31. * FMath::Sin(Phase);
	}
	for (const uint16 Id : Column)
	{
		if (Id == Index || (bBoth && (FindCell(Id) == Body || FindCell(Id) == Cap))) { continue; }
		OutMembers.Add(Id);
	}
	const FVector Point = Tile.Frame.TransformPosition(Seat);
	const FVector Offset = BankRelief(Point, BankHeight(Cell, Seat), BankMouthDistance(Tile, Point));
	OutMount = FTransform(Turn, Seat + Tile.Frame.InverseTransformVectorNoScale(Offset), FVector(Width, 1., 1.));
	return true;
}
