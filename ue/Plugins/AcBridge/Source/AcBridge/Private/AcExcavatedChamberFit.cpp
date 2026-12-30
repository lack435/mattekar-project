#include "AcExcavatedChamberFit.h"

#include "AcDarkChamber.h"
#include "AcDungeonGeneration.h"
#include "AcEarthDoorReducer.h"
#include "AcEarthTunnel.h"
#include "AcExcavatedPassageMesh.h"
#include "AcNarrowPassage.h"
#include "AcWorldStreamerTypes.h"
#include "Containers/Set.h"

bool AcExcavatedPassageMesh::FindMouthFrames(uint32 ChamberId, const FAcEnvCell& Chamber,
	const FAcEnvCellPortal& Portal, const FAcEnvCell& Passage, FTransform& OutChamber, FTransform& OutPassage)
{
	if (!Portal.bHasBounds)
	{
		return false;
	}
	// +Y points out of the chamber. Its two stacked polygons share the same
	// floor datum, whereas the adjoining tunnel may have a single opening.
	const FVector ToRender(100., -100., 100.);
	const FVector Center = ((Portal.Min + Portal.Max) * .5 * ToRender).GridSnap(.05);
	const FVector Floor(Center.X, Center.Y, 0.);
	const FVector Span = Portal.Max - Portal.Min;
	const bool bAlongX = FMath::Abs(Span.X) < .001;
	if (Span.Z < .01 || (bAlongX == (FMath::Abs(Span.Y) < .001)))
	{
		return false;
	}
	const double Turn = bAlongX ? 90. * FMath::Sign(Center.X) : (Center.Y < 0. ? 180. : 0.);
	const FQuat Rotation = FRotator(0., Turn, 0.).Quaternion();
	const FTransform RoomChart(Rotation, Rotation.RotateVector(-Floor));
	const FVector Delta = Chamber.AcRot.UnrotateVector(Passage.AcPos - Chamber.AcPos) * ToRender;
	const FVector Axis = Chamber.AcRot.UnrotateVector(Passage.AcRot.RotateVector(FVector::XAxisVector));
	const double Yaw = FMath::RoundToInt(FMath::Atan2(-Axis.Y, Axis.X) / UE_HALF_PI) * 90.;
	const FTransform Relative(FRotator(0., Yaw, 0.), Delta.GridSnap(.05));
	if (!AcChamberFit::FitsConnectorFrame(Chamber, Relative, Passage))
	{
		return false;
	}
	const FTransform HallChart = Relative * RoomChart;
	const double HalfWidth = FMath::Max(Span.X, Span.Y) * 50.;
	for (const FAcEnvCellPortal& Back : Passage.Portals)
	{
		if (!Back.bHasBounds || Back.OtherCell != (ChamberId & 0xffff))
		{
			continue;
		}
		const FVector A = HallChart.TransformPosition(Back.Min * ToRender);
		const FVector B = HallChart.TransformPosition(Back.Max * ToRender);
		// In these quarter-turn frames two opposite corners bound the entire
		// opening. Require the return link to cover this slice in the same plane.
		if (FMath::Max(FMath::Abs(A.Y), FMath::Abs(B.Y)) <= 2. &&
			FMath::Min(A.X, B.X) <= 2. - HalfWidth && FMath::Max(A.X, B.X) >= HalfWidth - 2. &&
			A.Z <= Portal.Min.Z * 100. + 2. && B.Z >= Portal.Max.Z * 100. - 2.)
		{
			OutChamber = RoomChart;
			OutPassage = HallChart;
			return true;
		}
	}
	return false;
}

TMap<uint32, AcChamberFit::FGradeFit> AcChamberFit::FindGradeFits(const AcDungeonGeneration::FBlockSnapshot& Block,
	const TMap<uint32, EPart>& Accepted, const TSet<uint32>& JoinedSockets)
{
	TMap<uint32, FGradeFit> Fits;
	TMap<uint32, uint32> NextGrade;
	TSet<uint32> HasPrevious;
	for (const TPair<uint32, EPart>& Pair : Accepted)
	{
		if (Pair.Value != EPart::Descent) { continue; }
		const FAcEnvCell& Grade = *Block.Find(Pair.Key);
		for (const FAcEnvCellPortal& Link : Grade.Portals)
		{
			const uint32 Id = (Pair.Key & 0xffff0000u) | Link.OtherCell;
			const EPart Part = Accepted.FindRef(Id);
			const bool bContinuous = Part == EPart::Descent;
			// FitFourWay also accepts standalone crossings. Only the joined
			// entry shares its sculpted rim with the foot of this descent.
			const bool bLanding = Part == EPart::LandingEntry && JoinedSockets.Contains(Id) && JoinedSockets.Contains(Pair.Key);
			if (!Link.bHasBounds || (!bContinuous && !bLanding && Part != EPart::GrayStraight && Part != EPart::Bend &&
				Part != EPart::GrayElbow && Part != EPart::ElbowToConnector)) { continue; }
			const bool bLower = Link.Min.Z < -5.;
			const FAcEnvCell& Other = *Block.Find(Id);
			if (!AcChamberFit::Reciprocal(Other, Pair.Key, Link, Grade)) { continue; }
			const FVector Rim(0., bLower ? 500. : -500., bLower ? -600. : 0.);
			if (bContinuous)
			{
				// Visit this seam only from above. A straight flight loses
				// exactly one storey per tile, so it cannot form a cycle.
				if (!bLower || !AcChamberFit::FitsConnectorFrame(Grade, FTransform(FVector(0., 1000., -600.)), Other)) { continue; }
				NextGrade.Add(Pair.Key, Id);
				HasPrevious.Add(Id);
				Fits.FindOrAdd(Id).Ends.Add({FVector(0., -500., 0.), false, true});
			}
			else
			{
				// Express the same end in the landing's frame. A turned
				// socket can meet either arm of the elbow.
				const FVector Scale(100., -100., 100.);
				const FVector Center = Grade.AcPos + Grade.AcRot.RotateVector(Rim / Scale);
				const FVector Local = Other.AcRot.UnrotateVector(Center - Other.AcPos) * Scale;
				const FVector End = Local.GridSnap(500.);
				if (!Local.Equals(End, .5) || End.Z != 0. || End.SizeSquared2D() != 250000.) { continue; }
				Fits.FindOrAdd(Id).Ends.Add({End, bLower, false});
			}
			Fits.FindOrAdd(Pair.Key).Ends.Add({Rim, bLower, bContinuous});
		}
	}
	for (const TPair<uint32, uint32>& Pair : NextGrade)
	{
		if (HasPrevious.Contains(Pair.Key)) { continue; }
		int32 Index = 0;
		for (uint32 Id = Pair.Value; Id; Id = NextGrade.FindRef(Id))
		{
			Fits.FindChecked(Id).FlightIndex = ++Index;
		}
	}
	return Fits;
}

bool AcChamberFit::Reciprocal(const FAcEnvCell& Other, uint32 Id, const FAcEnvCellPortal& Portal, const FAcEnvCell& Cell)
{
	const FVector Center = Cell.AcPos + Cell.AcRot.RotateVector((Portal.Min + Portal.Max) * .5);
	return Other.Portals.ContainsByPredicate([&](const FAcEnvCellPortal& Back) {
		return Back.OtherCell == (Id & 0xffff) && Back.bHasBounds &&
		       Center.Equals(Other.AcPos + Other.AcRot.RotateVector((Back.Min + Back.Max) * .5), .02);
	});
}

bool AcChamberFit::FitsConnectorFrame(const FAcEnvCell& Bay, const FTransform& Frame, const FAcEnvCell& Connector)
{
	const FVector ToAc(1., -1., 1.);
	const FVector Offset = Bay.AcRot.UnrotateVector(Connector.AcPos - Bay.AcPos);
	const FQuat Turn = Bay.AcRot.Inverse() * Connector.AcRot;
	return Offset.Equals(Frame.GetTranslation() * ToAc / 100., .005) &&
		Turn.RotateVector(FVector::XAxisVector).Equals(Frame.TransformVectorNoScale(FVector::XAxisVector) * ToAc, .0005) &&
		Turn.RotateVector(FVector::UpVector).Equals(FVector::UpVector, .0005);
}

FTransform AcChamberFit::ChamberFrame(int32 Key)
{
	const int32 Tile = Key / 4;
	return FTransform(FRotator(0., (Key % 4) * 90., 0.),
		FVector((Tile % 3) * 1000., ((Tile / 3) % 3) * 1000., (Tile / 9) * 600.));
}

// Four corner tiles face outwards, each with its own cap. An open
// corner has a separate lower cheek under the lintel. Match the drawn
// finishes only: a closed corner can also occur in unrelated palettes.
bool AcChamberFit::HasOchreCorner(const FAcEnvCell& Cell)
{
	constexpr uint32 Stone[] = {0x08000246, 0x08000249, 0, 0x08000248, 0x08000246, 0x08000247};
	uint32 Slots = 0;
	for (const FAcEnvCellPatch& Patch : Cell.Patches)
	{
		if (Patch.Slot >= UE_ARRAY_COUNT(Stone) || !Cell.Surfaces.IsValidIndex(Patch.Slot)) { return false; }
		uint32 Finish = Stone[Patch.Slot];
		if (Cell.ShapeKey == 0x02970000 && Patch.Slot < 2) { Finish = Stone[1 - Patch.Slot]; }
		if (Cell.ShapeKey == 0x02860000 || Cell.ShapeKey == 0x02990000) { Finish = 0x08000251; }
		if (Cell.Surfaces[Patch.Slot] != Finish) { return false; }
		Slots |= 1u << Patch.Slot;
	}
	switch (Cell.ShapeKey)
	{
	case 0x01EC0000: return Slots == 3 && Cell.Portals.Num() == 5;
	case 0x01EC0001: return Slots == 56 && Cell.Portals.Num() == 2;
	case 0x02970000: return Slots == 3 && Cell.Portals.Num() == 3;
	case 0x02860000:
	case 0x02990000: return Slots == 1 && Cell.Portals.Num() == 3;
	default: return false;
	}
}

uint8 AcChamberFit::MeasureSmallChamber(uint32 EntryId, TFunctionRef<const FAcEnvCell*(uint32)> FindCell,
	TMap<uint32, int32>& OutFrames)
{
	const FAcEnvCell& Entry = *FindCell(EntryId);
	TArray<uint32> Pending{EntryId};
	uint8 Floors = 0, Caps = 0, Doors = 0, Cheeks = 0, OpenCaps = 0;
	while (!Pending.IsEmpty())
	{
		const uint32 Id = Pending.Pop(EAllowShrinking::No);
		if (OutFrames.Contains(Id)) { continue; }
		const FAcEnvCell& Cell = *FindCell(Id);
		if (!AcChamberFit::HasOchreCorner(Cell)) { return 0; }
		const bool bRoof = Cell.ShapeKey == 0x02860000 || Cell.ShapeKey == 0x02990000;
		const bool bCheek = Cell.ShapeKey == 0x01EC0001;
		constexpr int32 Tiles[] = {0, 1, 4, 3};
		int32 Corner = 0;
		for (; Corner < 4; ++Corner)
		{
			const int32 Key = (Tiles[Corner] + (bRoof ? 9 : 0)) * 4 + Corner;
			if (AcChamberFit::FitsConnectorFrame(Entry, AcChamberFit::ChamberFrame(Key), Cell))
			{
				OutFrames.Add(Id, Key);
				break;
			}
		}
		if (Corner == 4) { return 0; }
		const uint8 Bit = 1u << Corner;
		uint8& Occupied = bRoof ? Caps : bCheek ? Cheeks : Floors;
		if (Occupied & Bit) { return 0; }
		Occupied |= Bit;
		if (Cell.ShapeKey == 0x01EC0000) { Doors |= Bit; }
		if (Cell.ShapeKey == 0x02860000) { OpenCaps |= Bit; }
		for (const FAcEnvCellPortal& Portal : Cell.Portals)
		{
			if (!Portal.bHasBounds) { return 0; }
			const uint32 Other = (Id & 0xffff0000u) | Portal.OtherCell;
			const FAcEnvCell* Neighbor = FindCell(Other);
			if (!Neighbor) { return 0; }
			// Outside, a single tunnel portal may span both door polygons.
			if ((bCheek || Cell.ShapeKey == 0x01EC0000) && FMath::IsNearlyEqual(Portal.Min.Y, 5., .002) &&
				FMath::IsNearlyEqual(Portal.Max.Y, 5., .002))
			{
				FTransform RoomChart = FTransform::Identity;
				FTransform HallChart = FTransform::Identity;
				if (!AcExcavatedPassageMesh::FindMouthFrames(Id, Cell, Portal, *Neighbor, RoomChart, HallChart))
				{
					return 0;
				}
				continue;
			}
			if (!AcChamberFit::Reciprocal(*Neighbor, Id, Portal, Cell)) { return 0; }
			Pending.Add(Other);
		}
	}
	return Floors == 15 && Caps == 15 && Doors == Cheeks && Doors == OpenCaps ? Doors : 0;
}

// Each source lives on its own mesh so that the vein, the light and
// the clearance check follow the same cell as it streams in and out.
bool AcExcavatedPassageMesh::FindSmallChamberLight(const FAcEnvCell& Cell,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell, FTransform& OutMount, bool& bOutCeiling,
	bool& bOutRecessed, TArray<uint16>& OutMembers)
{
	const bool bRoof = Cell.ShapeKey == 0x02860000 || Cell.ShapeKey == 0x02990000;
	if (!bRoof && Cell.ShapeKey != 0x01EC0000 && Cell.ShapeKey != 0x02970000) { return false; }
	if (!AcChamberFit::HasOchreCorner(Cell)) { return false; }

	// The two storeys share a frame. Start the survey at this corner's
	// lower cell, including when it has no opening of its own.
	uint16 Body = 0;
	for (const FAcEnvCellPortal& Portal : Cell.Portals)
	{
		const FAcEnvCell* Other = FindCell(Portal.OtherCell);
		if (!Other) { continue; }
		if (bRoof)
		{
			if (Other->ShapeKey != 0x01EC0000 && Other->ShapeKey != 0x02970000) { continue; }
			Body = Portal.OtherCell;
			break;
		}
		if (Other->ShapeKey != 0x02860000 && Other->ShapeKey != 0x02990000) { continue; }
		for (const FAcEnvCellPortal& Back : Other->Portals)
		{
			if (FindCell(Back.OtherCell) == &Cell) { Body = Back.OtherCell; break; }
		}
		break;
	}
	if (!Body) { return false; }
	TMap<uint32, int32> Found;
	const uint8 Doors = AcChamberFit::MeasureSmallChamber(Body, [&FindCell](uint32 Id) { return FindCell(Id); }, Found);
	if (!Doors) { return false; }

	// The first opening after a closed corner keeps the honey pocket.
	// The mesh chart instead starts at the lowest numbered opening.
	uint32 Primary = MAX_uint32;
	uint32 Reference = MAX_uint32;
	uint32 Anchor = MAX_uint32;
	for (const TPair<uint32, int32>& Member : Found)
	{
		const FAcEnvCell* Part = FindCell(Member.Key);
		if (Part == &Cell) { Anchor = Member.Key; }
		if (Part->ShapeKey != 0x01EC0000) { continue; }
		Reference = FMath::Min(Reference, Member.Key);
		const int32 Previous = (Member.Value + 3) % 4;
		if (Doors == 15 || !(Doors & (1u << Previous)))
		{
			Primary = FMath::Min(Primary, Member.Key);
		}
	}
	if (Anchor == MAX_uint32 || Primary == MAX_uint32) { return false; }
	const int32 Turn = Found.FindChecked(Primary) % 4;
	bOutCeiling = bRoof;
	bOutRecessed = bRoof || Turn != 0;
	if (bRoof)
	{
		if (Turn != 3) { return false; }
		// Offset the seam from the four-way join on the flat inner cap.
		// Sample the same sculpt as the mesh, in its reference frame.
		const FTransform ReferenceFrame = AcChamberFit::ChamberFrame(Found.FindChecked(Reference));
		const FVector Seat = ReferenceFrame.InverseTransformPosition(FVector(315., 327., 900.)) + FVector(500., 500., 0.);
		OutMount = FTransform(FRotator(0., -31., 90.), FVector(315., 327., ChamberRoofHeight(Seat) - 600.),
			FVector(2.2, 1., .86));
	}
	else if (Turn == 2)
	{
		// Both the closed and open corner have an intact side wall here.
		OutMount = FTransform(FRotator(0., -90., 0.), FVector(-502., 239., 417.), FVector(1.55, 1., 1.));
	}
	else if (Turn == 0)
	{
		OutMount.SetScale3D(FVector(1.85, 1., 1.25));
	}
	else { return false; }
	for (const TPair<uint32, int32>& Member : Found)
	{
		if (Member.Key != Anchor) { OutMembers.Add(Member.Key); }
	}
	return true;
}

// A nine-bay vault can have a folded or a flat crown. Start in the
// middle so the fit and the worn lanes do not depend on the first door.
bool AcChamberFit::IsSideChamberCenter(const FAcEnvCell& Cell)
{
	return Cell.ShapeKey == 0x02800000 && Cell.Surfaces.Contains(AcDarkChamber::OchreFloor);
}

uint8 AcChamberFit::MeasureSideChamber(uint32 CenterId, TFunctionRef<const FAcEnvCell*(uint32)> FindCell,
	TMap<uint32, int32>& OutFrames)
{
	const FAcEnvCell& Center = *FindCell(CenterId);
	if (!AcChamberFit::IsSideChamberCenter(Center)) { return 0; }
	const FAcEnvCellPortal* Up = Center.Portals.FindByPredicate([](const FAcEnvCellPortal& Portal)
	{
		return Portal.bHasBounds && FMath::IsNearlyEqual(Portal.Min.Z, 6., .002);
	});
	const uint32 Block = CenterId & 0xffff0000u;
	const FAcEnvCell* Crown = Up ? FindCell(Block | Up->OtherCell) : nullptr;
	if (!Crown) { return 0; }
	const bool bFold = Crown->ShapeKey == 0x027E0000;
	TArray<uint32> Pending{CenterId};
	uint32 Occupied = 0;
	uint8 Doors = 0, Cheeks = 0;
	while (!Pending.IsEmpty())
	{
		const uint32 Id = Pending.Pop(EAllowShrinking::No);
		if (OutFrames.Contains(Id)) { continue; }
		const FAcEnvCell& Part = *FindCell(Id);
		const FVector Local = Center.AcRot.UnrotateVector(Part.AcPos - Center.AcPos);
		const int32 X = FMath::RoundToInt(Local.X / 10.);
		const int32 Y = FMath::RoundToInt(-Local.Y / 10.);
		if (FMath::Abs(X) > 1 || FMath::Abs(Y) > 1) { return 0; }
		const bool bRoof = Local.Z > 3.;
		const bool bMiddle = !X && !Y;
		const bool bCorner = X && Y;
		const int32 Tile = 4 + X + 3 * Y + (bRoof ? 9 : 0);
		constexpr int32 Turns[] = {0, 1, 1, 0, 0, 2, 3, 3, 2};
		const int32 Turn = Turns[Tile % 9];
		const int32 Key = 4 * Tile + Turn;
		FTransform Frame = AcChamberFit::ChamberFrame(Key);
		Frame.AddToTranslation(FVector(-1000., -1000., 0.));
		if (!AcChamberFit::FitsConnectorFrame(Center, Frame, Part)) { return 0; }

		const bool bDoor = !bRoof && !bCorner && !bMiddle && (Part.ShapeKey >> 16) == 0x028B;
		const bool bCheek = bDoor && Part.ShapeKey == 0x028B0000;
		const uint32 RoofShape = bFold ? (bMiddle ? 0x027E0000 : bCorner ? 0x02980000 : 0x028E0000) :
			(bMiddle ? 0x02810000 : bCorner ? 0x02990000 : 0x02AE0000);
		const uint32 FloorShape = bMiddle ? 0x02800000 : bCorner ? 0x02970000 :
			bDoor ? (bCheek ? 0x028B0000 : 0x028B0001) : 0x02940000;
		if (Part.ShapeKey != (bRoof ? RoofShape : FloorShape) || Part.Patches.IsEmpty()) { return 0; }
		for (const FAcEnvCellPatch& Patch : Part.Patches)
		{
			if (!Part.Surfaces.IsValidIndex(Patch.Slot) || Patch.Outline.Num() < 3) { return 0; }
			const uint32 Finish = bRoof ? AcDarkChamber::OchreRoof :
				(bCheek && Patch.Slot == 2) ? 0x08000247u :
				Patch.Normal.Z > .5 ? AcDarkChamber::OchreFloor : AcDarkChamber::OchreWall;
			if (Part.Surfaces[Patch.Slot] != Finish) { return 0; }
		}
		const uint32 Bit = 1u << (bCheek ? 18 + Turn : Tile);
		if (Occupied & Bit) { return 0; }
		Occupied |= Bit;
		if (bDoor) { (bCheek ? Cheeks : Doors) |= 1u << Turn; }
		OutFrames.Add(Id, Key);
		const int32 Links = bMiddle ? 5 : bCorner ? 3 : bCheek ? 2 : bDoor ? 6 : 4;
		if (Part.Portals.Num() != Links) { return 0; }
		for (const FAcEnvCellPortal& Portal : Part.Portals)
		{
			const uint32 Next = Block | Portal.OtherCell;
			const FAcEnvCell* Other = FindCell(Next);
			if (!Other || !Portal.bHasBounds) { return 0; }
			if (bDoor && FMath::IsNearlyEqual(Portal.Min.X, -5., .002) && FMath::IsNearlyEqual(Portal.Max.X, -5., .002))
			{
				FTransform Room = FTransform::Identity, Hall = FTransform::Identity;
				if (!AcExcavatedPassageMesh::FindMouthFrames(Id, Part, Portal, *Other, Room, Hall)) { return 0; }
				continue;
			}
			if (!AcChamberFit::Reciprocal(*Other, Id, Portal, Part)) { return 0; }
			Pending.Add(Next);
		}
	}
	return (Occupied & 0x3ffffu) == 0x3ffffu && Doors == Cheeks ? Doors : 0;
}

// One vein in each high bank and one in the vault. A fixture at the
// pedestal can take over the middle without putting the corners out.
bool AcExcavatedPassageMesh::FindSideChamberLight(const FAcEnvCell& Cell,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell, FTransform& OutMount, bool& bOutCeiling, TArray<uint16>& OutMembers)
{
	const bool bRoof = Cell.ShapeKey == 0x027E0000 || Cell.ShapeKey == 0x02810000;
	if (bRoof ? !Cell.Surfaces.Contains(AcDarkChamber::OchreRoof) :
		Cell.ShapeKey != 0x02970000 || !Cell.Surfaces.Contains(AcDarkChamber::OchreWall)) { return false; }
	const auto CenterLink = [&](const FAcEnvCell& Part)
	{
		return Part.Portals.FindByPredicate([&](const FAcEnvCellPortal& Link)
		{
			const FAcEnvCell* Other = FindCell(Link.OtherCell);
			return Other && AcChamberFit::IsSideChamberCenter(*Other);
		});
	};
	const FAcEnvCellPortal* Center = bRoof ? CenterLink(Cell) : nullptr;
	if (!bRoof)
	{
		for (const FAcEnvCellPortal& Link : Cell.Portals)
		{
			const FAcEnvCell* Bank = FindCell(Link.OtherCell);
			if (!Bank) { continue; }
			Center = CenterLink(*Bank);
			if (Center) { break; }
		}
	}
	if (!Center) { return false; }
	TMap<uint32, int32> Frames;
	if (!AcChamberFit::MeasureSideChamber(Center->OtherCell, [&](uint32 Id) { return FindCell(static_cast<uint16>(Id)); }, Frames)) { return false; }
	int32 Anchor = INDEX_NONE;
	for (const TPair<uint32, int32>& Pair : Frames)
	{
		if (FindCell(static_cast<uint16>(Pair.Key)) == &Cell) { Anchor = Pair.Value; break; }
	}
	if (Anchor == INDEX_NONE) { return false; }
	bOutCeiling = bRoof;
	if (bRoof)
	{
		const FVector Seat(1115., 931., 900.);
		OutMount = FTransform(FRotator(0., -32., 90.), FVector(115., -69., ChamberRoofHeight(Seat) - 600.), FVector(2.6, 1., 1.));
		OutMembers.Add(Center->OtherCell);
	}
	else
	{
		const int32 Turn = Anchor % 4;
		const bool bCool = Turn == 1 || Turn == 3;
		OutMount = FTransform(FRotator(0., -90., 0.), FVector(-502., 313., 417.), FVector(bCool ? 1.21 : 1.55, 1., 1.));
		for (const FAcEnvCellPortal& Link : Cell.Portals)
		{
			if (Frames.Contains(Link.OtherCell)) { OutMembers.Add(Link.OtherCell); }
		}
	}
	return true;
}

TMap<uint32, TArray<AcChamberFit::FFittedEnd>> AcChamberFit::FindFittedEnds(const AcDungeonGeneration::FBlockSnapshot& Block,
	const TMap<uint32, EPart>& Accepted, const TMap<uint32, EPart>& WarmCandidates, const TMap<uint32, AcNarrowPassage::FRun>& Narrow)
{
	TMap<uint32, TArray<FFittedEnd>> FittedEnds;
	for (const TPair<uint32, EPart>& Pair : Accepted)
	{
		const uint32 Id = Pair.Key;
		const AcNarrowPassage::FRun* Run = Narrow.Find(Id);
		if (Run ? !Run->bOchre : !WarmCandidates.Contains(Id)) { continue; }
		const FAcEnvCell& Cell = *Block.Find(Id);
		const auto FindPart = [&](uint16 Index) { return Block.Find((Id & 0xffff0000u) | Index); };
		for (const FAcEnvCellPortal& Link : Cell.Portals)
		{
			const uint32 OtherId = (Id & 0xffff0000u) | Link.OtherCell;
			if (Accepted.Contains(OtherId) || !Link.bHasBounds) { continue; }
			const FAcEnvCell* Other = Block.Find(OtherId);
			if (!Other || !AcEarthTunnel::IsStyled(*Other) || !Reciprocal(*Other, Id, Link, Cell)) { continue; }
			FVector End = (Link.Min + Link.Max) * FVector(50., -50., 0.);
			End.Z = Link.Min.Z * 100.;
			// A doorway that opens on a plaster room keeps its saved arch.
			AcEarthDoorReducer::FPassage Door;
			if (Run && AcEarthDoorReducer::Measure(Link.OtherCell, FindPart, Door) && Door.bOchre && Door.Throat == (Id & 0xffffu))
			{
				FittedEnds.FindOrAdd(Id).AddUnique({End, EFittedJoin::Doorway});
				continue;
			}
			// Fitted earth mouths have a rounded outline inside the native
			// opening. Of the narrow runs, only a vaulted blind end fits.
			if ((Run && Run->EndWall.Recess <= 0.) || !Link.bEarthOpening ||
				!AcEarthTunnel::HasMatchingEarthOpening(Cell, Link, *Other) || !FMath::IsNearlyEqual(End.Size2D(), 500., .1)) { continue; }
			FittedEnds.FindOrAdd(Id).AddUnique({End.GridSnap(.05), Run ? EFittedJoin::Blind : EFittedJoin::Lip});
		}
	}
	return FittedEnds;
}

void AcChamberFit::JoinFittedEnds(FProcMeshSection& Section, TConstArrayView<FFittedEnd> Ends)
{
	for (const FFittedEnd& End : Ends)
	{
		switch (End.Join)
		{
		case EFittedJoin::Lip: AcExcavatedPassageMesh::JoinFittedEnd(Section, End.Point); break;
		case EFittedJoin::Blind: AcExcavatedPassageMesh::CloseFittedEnd(Section, End.Point); break;
		case EFittedJoin::Doorway: AcExcavatedPassageMesh::MeetDoorway(Section, End.Point); break;
		}
	}
}
