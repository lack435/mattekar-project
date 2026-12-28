#include "AcExcavatedPassage.h"

#include "AcDarkChamber.h"
#include "AcExcavatedChamberFit.h"
#include "AcDungeonGenerationService.h"
#include "AcEarthCrossing.h"
#include "AcEarthDoorReducer.h"
#include "AcEarthPillars.h"
#include "AcEarthTunnel.h"
#include "AcEnvCellProfile.h"
#include "AcExcavatedPassageMesh.h"
#include "AcMineShoring.h"
#include "AcNarrowPassage.h"
#include "AcVaultedChamber.h"
#include "Components/StaticMeshComponent.h"
#include "Dom/JsonValue.h"
#include "Engine/Texture.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "ProceduralMeshComponent.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

namespace
{
using AcChamberFit::EPart;
using AcChamberFit::FGradeFit;

struct FPassageProfile
{
	EPart Part = EPart::None;
	FBox Bounds{ForceInit};
	TArray<AcEnvCellProfile::FFace> Faces;
	TArray<FBox> Openings;
};
} // namespace

static const FPassageProfile ChamberProfiles[] = {
#include "AcExcavatedChamberProfiles.inl"
};

// Bind one measured passage kit to either stone palette. Only the drawn
// faces change. Every fit still checks the planes, area and physical openings.
static TConstArrayView<FPassageProfile> PassageProfiles(bool bOchre)
{
	static const FPassageProfile Dark[] = {
#include "AcExcavatedPassageProfiles.inl"
	};
	if (!bOchre) { return Dark; }
	static const TArray<FPassageProfile> Ochre = []
	{
		TArray<FPassageProfile> Result;
		for (const FPassageProfile& Source : Dark)
		{
			FPassageProfile& Profile = Result.Add_GetRef(Source);
			for (AcEnvCellProfile::FFace& Face : Profile.Faces)
			{
				switch (Face.Finish)
				{
				case 0x0800017A: Face.Finish = 0x08000246; break;
				case 0x0800017C: Face.Finish = 0x08000245; break;
				case 0x080003B8: Face.Finish = 0x08000247; break;
				case 0x080003B9: Face.Finish = 0x08000248; break;
				default: checkNoEntry(); break;
				}
			}
		}
		return Result;
	}();
	return Ochre;
}

static EPart IdentifyPassage(const FAcEnvCell& Cell, TConstArrayView<FPassageProfile> Profiles)
{
	for (const FPassageProfile& Profile : Profiles)
	{
		// A chamber can split one physical opening into multiple links.
		// Matches checks every link and requires both ends to be present.
		// Only internal hubs require exactly one link per opening. A mouth can
		// face several cells across a shared exterior opening.
		const bool bHub = Profile.Part == EPart::Center || Profile.Part == EPart::Landing || Profile.Part == EPart::GrayElbow;
		if ((!bHub || Cell.Portals.Num() == Profile.Openings.Num()) &&
			AcEnvCellProfile::Matches(Cell, Profile.Faces, Profile.Bounds, Profile.Openings))
		{
			return Profile.Part;
		}
	}
	return EPart::None;
}

// The short connector runs along local +X, the descending passage along +Y.
static FTransform PassageToBay(EPart Mouth, EPart Part)
{
	const double Yaw = Mouth == EPart::PositiveY ? 90. : (Mouth == EPart::NegativeX ? 180. : 0.);
	const FQuat Turn = FRotator(0., Yaw, 0.).Quaternion();
	const FQuat Rotation = Part == EPart::Descent ? FRotator(0., Yaw - 90., 0.).Quaternion() : Turn;
	return FTransform(Rotation, Turn.RotateVector(FVector(1000., 0., 0.)));
}

// Both mouths must belong to this turn. A connector already extended from a
// three-way owns its west mouth up to the inner socket.
static void FitGrayElbow(const AcDungeonGeneration::FBlockSnapshot& Block, const TMap<uint32, EPart>& Candidates,
	uint32 CenterId, TMap<uint32, EPart>& Accepted)
{
	const FAcEnvCell& Center = *Block.Find(CenterId);
	uint32 WestId = 0, NorthId = 0;
	for (const FAcEnvCellPortal& Portal : Center.Portals)
	{
		const uint32 Id = (CenterId & 0xffff0000u) | Portal.OtherCell;
		const EPart Part = Candidates.FindRef(Id);
		if (Part != EPart::Connector && Part != EPart::ElbowNorthMouth) { return; }
		const FAcEnvCell& Mouth = *Block.Find(Id);
		if (!Center.AcPos.Equals(Mouth.AcPos, .005) || !Center.AcRot.Equals(Mouth.AcRot, .0005) ||
			!AcChamberFit::Reciprocal(Mouth, CenterId, Portal, Center)) { return; }
		if (Part == EPart::Connector) { WestId = Id; }
		else { NorthId = Id; }
	}
	if (!WestId || !NorthId) { return; }
	const bool bMeetsConnector = Accepted.FindRef(WestId) == EPart::Connector;
	if (!bMeetsConnector) { Accepted.Add(WestId, EPart::GrayElbow); }
	const EPart Fit = bMeetsConnector ? EPart::ElbowToConnector : EPart::GrayElbow;
	Accepted.Add(CenterId, Fit);
	Accepted.Add(NorthId, Fit);
}

static void FitSmallChamber(const AcDungeonGeneration::FBlockSnapshot& Block, uint32 EntryId,
	TMap<uint32, EPart>& Accepted, TMap<uint32, int32>& Frames, TMap<uint32, AcExcavatedPassageMesh::FChamberDoors>& Openings)
{
	if (Openings.Contains(EntryId)) { return; }
	TMap<uint32, int32> Found;
	const uint8 Doors = AcChamberFit::MeasureSmallChamber(EntryId, [&Block](uint32 Id) { return Block.Find(Id); }, Found);
	if (!Doors) { return; }
	// Use the same reference corner regardless of iteration order.
	for (const TPair<uint32, int32>& Member : Found)
	{
		if (Member.Key < EntryId && Block.Find(Member.Key)->ShapeKey == 0x01EC0000) { return; }
	}
	for (const TPair<uint32, int32>& Member : Found)
	{
		Frames.Add(Member.Key, Member.Value);
		Accepted.Add(Member.Key, EPart::ChamberBody);
		Openings.Add(Member.Key, AcExcavatedPassageMesh::FChamberDoors{Doors, 0});
	}
}

// The only shared-floor and cap profiles admitted are reached from this entrance
// through reciprocal openings in its two-storey, three-by-three chamber.
static bool ChamberTile(const FAcEnvCell& Entry, const FAcEnvCell& Cell, int32& OutKey, int32& OutSlot)
{
	const FVector Offset = Entry.AcRot.UnrotateVector(Cell.AcPos - Entry.AcPos) * FVector(1., -1., 1.);
	const int32 X = FMath::RoundToInt(Offset.X / 10.), Y = FMath::RoundToInt(Offset.Y / 10.);
	const int32 Z = FMath::RoundToInt(Offset.Z / 6.);
	if (X < 0 || X > 2 || Y < 0 || Y > 2 || Z < 0 || Z > 1) { return false; }
	const FVector Axis = Entry.AcRot.UnrotateVector(Cell.AcRot.RotateVector(FVector::XAxisVector));
	const int32 Quarter = (FMath::RoundToInt(FMath::Atan2(-Axis.Y, Axis.X) / UE_HALF_PI) + 4) % 4;
	const int32 Tile = X + 3 * Y + 9 * Z;
	OutKey = 4 * Tile + Quarter;
	if (!AcChamberFit::FitsConnectorFrame(Entry, AcChamberFit::ChamberFrame(OutKey), Cell)) { return false; }
	const bool bEntry = X == 0 && Y == 0, bExit = X == 2 && Y == 1;
	const bool bCorner = X != 1 && Y != 1, bMiddle = X == 1 && Y == 1;
	EPart Main;
	if (Z == 1) { Main = bEntry ? EPart::ChamberCapEntry : bCorner ? EPart::ChamberCapCorner : bMiddle ? EPart::ChamberCapCenter : EPart::ChamberCapEdge; }
	else { Main = bEntry ? EPart::ChamberEntry : bExit ? EPart::ChamberExit : bCorner ? EPart::ChamberCorner : bMiddle ? EPart::ChamberFloor : EPart::ChamberBank; }
	const auto Matches = [&Cell](EPart Kind)
	{
		const auto& Profile = ChamberProfiles[static_cast<int32>(Kind) - static_cast<int32>(EPart::ChamberEntry)];
		return AcEnvCellProfile::Matches(Cell, Profile.Faces, Profile.Bounds, Profile.Openings);
	};
	OutSlot = Tile;
	if (Matches(Main)) { return true; }
	if (Z == 0 && (bEntry || bExit))
	{
		OutSlot = bEntry ? 18 : 19;
		return Matches(bEntry ? EPart::ChamberThroat : EPart::ChamberExitThroat);
	}
	return false;
}

static void FitChamberShell(const AcDungeonGeneration::FBlockSnapshot& Block, uint32 EntryId,
	TMap<uint32, EPart>& Accepted, TMap<uint32, int32>& Frames, TMap<uint32, uint32>& Owners)
{
	const FAcEnvCell& Entry = *Block.Find(EntryId);
	TArray<uint32> Pending{EntryId};
	TMap<uint32, int32> Found;
	TSet<int32> Slots;
	TSet<uint32> Visited;
	while (!Pending.IsEmpty())
	{
		const uint32 Id = Pending.Pop(EAllowShrinking::No);
		if (Visited.Contains(Id)) { continue; }
		Visited.Add(Id);
		const FAcEnvCell& Cell = *Block.Find(Id);
		int32 Key = 0, Slot = 0;
		if (!ChamberTile(Entry, Cell, Key, Slot)) { continue; }
		if (Slots.Contains(Slot)) { return; }
		Slots.Add(Slot);
		Found.Add(Id, Key);
		for (const FAcEnvCellPortal& Portal : Cell.Portals)
		{
			const uint32 Other = (Id & 0xffff0000u) | Portal.OtherCell;
			const FAcEnvCell* Neighbor = Block.Find(Other);
			if (Neighbor && !Visited.Contains(Other) && AcChamberFit::Reciprocal(*Neighbor, Id, Portal, Cell)) { Pending.Add(Other); }
		}
	}
	if (Slots.Num() == 20)
	{
		for (const TPair<uint32, int32>& Member : Found)
		{
			Accepted.Add(Member.Key, EPart::ChamberBody);
			Owners.Add(Member.Key, EntryId);
		}
		Frames.Append(Found);
	}
}

// Measure the route in the entrance frame. A floor tile alone occurs in many unrelated rooms.
static void FitChamberApproach(const AcDungeonGeneration::FBlockSnapshot& Block, uint32 EntryId,
	TMap<uint32, EPart>& Accepted, TMap<uint32, int32>& Frames, TMap<uint32, uint32>& Owners)
{
	const FAcEnvCell& Entry = *Block.Find(EntryId);
	const auto Neighbor = [&](uint32 From, EPart Kind, const FTransform& Frame) -> uint32
	{
		const FAcEnvCell& Source = *Block.Find(From);
		const FPassageProfile& Profile = ChamberProfiles[static_cast<int32>(Kind) - static_cast<int32>(EPart::ChamberEntry)];
		for (const FAcEnvCellPortal& Portal : Source.Portals)
		{
			const uint32 Id = (From & 0xffff0000u) | Portal.OtherCell;
			const FAcEnvCell* Cell = Block.Find(Id);
			if (Cell && AcChamberFit::FitsConnectorFrame(Entry, Frame, *Cell) && AcChamberFit::Reciprocal(*Cell, From, Portal, Source) &&
				AcEnvCellProfile::Matches(*Cell, Profile.Faces, Profile.Bounds, Profile.Openings))
			{
				return Id;
			}
		}
		return 0;
	};
	const uint32 Throat = Neighbor(EntryId, EPart::ChamberThroat, FTransform::Identity);
	const uint32 Bank = Neighbor(EntryId, EPart::ChamberBank, FTransform(FVector(0., 1000., 0.)));
	if (!Throat || !Bank) { return; }
	const uint32 Floor = Neighbor(Bank, EPart::ChamberFloor, FTransform(FRotator(0., -90., 0.), FVector(1000., 1000., 0.)));
	if (!Floor || !Neighbor(Floor, EPart::ChamberExit, FTransform(FRotator(0., 180., 0.), FVector(2000., 1000., 0.)))) { return; }
	Accepted.Add(EntryId, EPart::ChamberEntry);
	Accepted.Add(Throat, EPart::ChamberThroat);
	Accepted.Add(Bank, EPart::ChamberBank);
	Accepted.Add(Floor, EPart::ChamberFloor);
	FitChamberShell(Block, EntryId, Accepted, Frames, Owners);
}

using FMouthCharts = TMap<uint32, TArray<FTransform>>;

// A tile can be split into a lintel and throat, or a short inlet and a
// junction. Continue across connected pieces sharing the same local frame.
static void VisitTile(const AcDungeonGeneration::FBlockSnapshot& Block, const TMap<uint32, EPart>& Accepted,
	uint32 Start, TFunctionRef<bool(uint32)> MarkNewPiece)
{
	const FAcEnvCell& Tile = *Block.Find(Start);
	const bool bRoom = Accepted.FindRef(Start) == EPart::DarkChamber;
	TArray<uint32> Pending{Start};
	while (!Pending.IsEmpty())
	{
		const uint32 Id = Pending.Pop(EAllowShrinking::No);
		if (!MarkNewPiece(Id)) { continue; }
		for (const FAcEnvCellPortal& Link : Block.Find(Id)->Portals)
		{
			const uint32 NeighborId = (Id & 0xffff0000u) | Link.OtherCell;
			const EPart Part = Accepted.FindRef(NeighborId);
			const bool bSameKit = bRoom ? Part == EPart::DarkChamber :
				Part == EPart::ChamberBody || (Part != EPart::None && Part < EPart::DarkChamber);
			if (bSameKit && AcChamberFit::FitsConnectorFrame(Tile, FTransform::Identity, *Block.Find(NeighborId)))
			{
				Pending.Add(NeighborId);
			}
		}
	}
}

static void AddTileChart(const AcDungeonGeneration::FBlockSnapshot& Block, const TMap<uint32, EPart>& Accepted,
	uint32 Start, const FTransform& Frame, FMouthCharts& OutMouths)
{
	VisitTile(Block, Accepted, Start, [&](uint32 Id)
	{
		TArray<FTransform>& Charts = OutMouths.FindOrAdd(Id);
		if (Charts.ContainsByPredicate([&](const FTransform& Chart) { return Chart.Equals(Frame, .001); })) { return false; }
		Charts.Add(Frame);
		return true;
	});
}

// The four bits in junction.hlsl address +X, -X, +Y, -Y in mesh space.
// Only the outer ends of the ten-metre passage tiles share these planes.
static uint8 PassageEndBit(const FVector& Center)
{
	const FVector End(Center.X, -Center.Y, 0.);
	if (End.Equals(FVector(5., 0., 0.), .02)) { return 1; }
	if (End.Equals(FVector(-5., 0., 0.), .02)) { return 2; }
	if (End.Equals(FVector(0., 5., 0.), .02)) { return 4; }
	if (End.Equals(FVector(0., -5., 0.), .02)) { return 8; }
	return 0;
}

static TMap<uint32, uint8> FindMixedEnds(const AcDungeonGeneration::FBlockSnapshot& Block,
	const TMap<uint32, EPart>& Accepted, TFunctionRef<bool(uint32)> IsWarm)
{
	TMap<uint32, uint8> Ends;
	const auto Mark = [&](uint32 Start, uint8 Bit)
	{
		VisitTile(Block, Accepted, Start, [&](uint32 Id)
		{
			uint8& Mask = Ends.FindOrAdd(Id);
			if (Mask & Bit) { return false; }
			Mask |= Bit;
			return true;
		});
	};
	for (const TPair<uint32, EPart>& Pair : Accepted)
	{
		if (Pair.Value >= EPart::DarkChamber) { continue; }
		const FAcEnvCell& Cell = *Block.Find(Pair.Key);
		for (const FAcEnvCellPortal& Portal : Cell.Portals)
		{
			const uint32 Id = (Pair.Key & 0xffff0000u) | Portal.OtherCell;
			if (Id <= Pair.Key || !Portal.bHasBounds) { continue; }
			const EPart OtherPart = Accepted.FindRef(Id);
			if (OtherPart == EPart::None || OtherPart >= EPart::DarkChamber) { continue; }
			// Diagonal bends expose warmer stone within a palette. Grades already blend their own rims.
			const bool bBendJoin = (Pair.Value == EPart::Bend) != (OtherPart == EPart::Bend);
			const bool bGrade = Pair.Value == EPart::Descent || OtherPart == EPart::Descent;
			if ((!bBendJoin || bGrade) && IsWarm(Pair.Key) == IsWarm(Id)) { continue; }
			const FAcEnvCell& Other = *Block.Find(Id);
			const FVector Center = (Portal.Min + Portal.Max) * .5;
			const uint8 End = PassageEndBit(Center);
			const uint8 OtherEnd = PassageEndBit(Other.AcRot.UnrotateVector(Cell.AcPos - Other.AcPos + Cell.AcRot.RotateVector(Center)));
			if (End && OtherEnd && AcChamberFit::Reciprocal(Other, Pair.Key, Portal, Cell))
			{
				Mark(Pair.Key, End);
				Mark(Id, OtherEnd);
			}
		}
	}
	return Ends;
}

static FMouthCharts FitChamberMouths(const AcDungeonGeneration::FBlockSnapshot& Block,
	const TMap<uint32, EPart>& Accepted, const TMap<uint32, AcNarrowPassage::FRun>& Narrow,
	const TMap<uint32, AcDarkChamber::FTile>& DarkTiles, FMouthCharts& OutDarkJoins, FMouthCharts& OutDarkCharts)
{
	FMouthCharts Mouths;
	for (const TPair<uint32, EPart>& Member : Accepted)
	{
		const bool bDark = Member.Value == EPart::DarkChamber;
		if (!bDark && Member.Value != EPart::ChamberBody)
		{
			continue;
		}
		const FAcEnvCell& Wall = *Block.Find(Member.Key);
		for (const FAcEnvCellPortal& Portal : Wall.Portals)
		{
			const uint32 OtherId = (Member.Key & 0xffff0000u) | Portal.OtherCell;
			const EPart Kind = Accepted.FindRef(OtherId);
			// Every generated passage uses the shared finish. Native neighbours
			// and the masked approach overlays have no matching material.
			if (Kind == EPart::None || Kind >= EPart::DarkChamber)
			{
				continue;
			}
			const FAcEnvCell& Passage = *Block.Find(OtherId);
			FTransform RoomChart = FTransform::Identity;
			FTransform HallChart = FTransform::Identity;
			if (AcExcavatedPassageMesh::FindMouthFrames(Member.Key, Wall, Portal, Passage, RoomChart, HallChart))
			{
				if (bDark)
				{
					// The dropped room meets ochre ramps directly. Their end
					// rings share the same level cross section as a flat hall.
					const AcDarkChamber::FTile& Tile = DarkTiles.FindChecked(Member.Key);
					const bool bOchre = Tile.IsOchre();
					const AcNarrowPassage::FRun* Run = Narrow.Find(OtherId);
					if (!Run && Tile.IsBankedRoom())
					{
						// A bank's throat and lintel can both link to one full-width
						// passage end. Give it one chart, or the second identical
						// distance cancels the blend. Keep the native wide profile
						// out of the narrow arch deformation.
						AddTileChart(Block, Accepted, Member.Key, RoomChart, Mouths);
						AddTileChart(Block, Accepted, Member.Key, RoomChart, OutDarkCharts);
						AddTileChart(Block, Accepted, OtherId, HallChart, Mouths);
						AddTileChart(Block, Accepted, OtherId, HallChart, OutDarkCharts);
						continue;
					}
					if (!Run || Run->Count != 2 || Run->bHub || Run->bFan || (!bOchre && Run->bGrade) ||
						Run->bOchre != bOchre) { continue; }
					const auto Matches = [&](const AcNarrowPassage::FOpening& End)
					{
						const FVector Span = HallChart.TransformVectorNoScale(End.HalfSpan).GetAbs();
						return !End.bJoined && HallChart.TransformPosition(End.Center).IsNearlyZero(.01) &&
							Span.Equals(FVector(500. / 3., 0., 0.), .01);
					};
					if (!Matches(Run->Ends[0]) && !Matches(Run->Ends[1])) { continue; }
					OutDarkJoins.FindOrAdd(Member.Key).Add(RoomChart);
					OutDarkJoins.FindOrAdd(OtherId).Add(HallChart);
					// A short throat can end before the material fades. Continue
					// the chart onto the room floor, but only deform the actual rim.
					if (Tile.IsBankedRoom())
					{
						AddTileChart(Block, Accepted, Member.Key, RoomChart, Mouths);
						AddTileChart(Block, Accepted, Member.Key, RoomChart, OutDarkCharts);
					}
					else
					{
						Mouths.FindOrAdd(Member.Key).Add(RoomChart);
						OutDarkCharts.FindOrAdd(Member.Key).Add(RoomChart);
					}
					OutDarkCharts.FindOrAdd(OtherId).Add(HallChart);
					Mouths.FindOrAdd(OtherId).Add(HallChart);
					continue;
				}
				AddTileChart(Block, Accepted, Member.Key, RoomChart, Mouths);
				AddTileChart(Block, Accepted, OtherId, HallChart, Mouths);
			}
		}
	}
	for (TPair<uint32, TArray<FTransform>>& Pair : Mouths)
	{
		Pair.Value.Sort([](const FTransform& A, const FTransform& B) { return A.Rotator().Yaw < B.Rotator().Yaw; });
	}
	return Mouths;
}

// A four-way is a center and four distinct mouths in the same frame. Only a fitted
// descent at the +X mouth extends the sculpt past the crossing's native socket.
static void FitFourWay(const AcDungeonGeneration::FBlockSnapshot& Block, const TMap<uint32, EPart>& Candidates,
	uint32 CenterId, TMap<uint32, EPart>& Accepted, TSet<uint32>& JoinedSockets)
{
	const FAcEnvCell& Center = *Block.Find(CenterId);
	const uint32 BlockId = CenterId & 0xffff0000u;
	TMap<uint32, EPart> Members;
	TSet<EPart> Seen;
	uint32 EntryId = 0;
	for (const FAcEnvCellPortal& Portal : Center.Portals)
	{
		const uint32 Id = BlockId | Portal.OtherCell;
		const EPart Part = Candidates.FindRef(Id);
		if (Part < EPart::LandingNorth || Part > EPart::LandingFar || Seen.Contains(Part)) { return; }
		const FAcEnvCell& Mouth = *Block.Find(Id);
		if (!Center.AcPos.Equals(Mouth.AcPos, .005) || !Center.AcRot.Equals(Mouth.AcRot, .0005) ||
			!AcChamberFit::Reciprocal(Mouth, CenterId, Portal, Center)) { return; }
		if (Part == EPart::LandingEntry) { EntryId = Id; }
		Seen.Add(Part);
		Members.Add(Id, Part);
	}
	if (Seen.Num() != 4) { return; }
	Members.Add(CenterId, EPart::Landing);
	Accepted.Append(Members);

	const FAcEnvCell& Entry = *Block.Find(EntryId);
	// A shared chamber opening keeps its native rim for all of its neighbors.
	if (Entry.Portals.Num() != 2) { return; }
	const FTransform ToLanding(FRotator(0., -90., 0.), FVector(0., 1000., -600.));
	for (const FAcEnvCellPortal& Door : Entry.Portals)
	{
		const uint32 RampId = BlockId | Door.OtherCell;
		if (Accepted.FindRef(RampId) != EPart::Descent) { continue; }
		const FAcEnvCell& Ramp = *Block.Find(RampId);
		if (AcChamberFit::FitsConnectorFrame(Ramp, ToLanding, Entry) && AcChamberFit::Reciprocal(Ramp, EntryId, Door, Entry))
		{
			JoinedSockets.Add(RampId);
			for (const TPair<uint32, EPart>& Member : Members) { JoinedSockets.Add(Member.Key); }
			return;
		}
	}
}

// Assemble each palette independently so a partial crossing cannot borrow
// a mouth from a different kit. Prefer a continuous sculpt through a grade
// when the three-way and landing line up.
static void FitPassageNetwork(const AcDungeonGeneration::FBlockSnapshot& Block, const TMap<uint32, EPart>& Candidates,
	TMap<uint32, EPart>& Accepted, TMap<uint32, EPart>& Extensions, TSet<uint32>& JoinedSockets)
{
	if (Candidates.IsEmpty()) { return; }
	for (const TPair<uint32, FAcEnvCell>& Pair : Block.Cells)
	{
		if (Candidates.FindRef(Pair.Key) != EPart::Center)
		{
			continue;
		}
		TSet<EPart> Seen;
		TArray<uint32> Mouths;
		for (const FAcEnvCellPortal& Portal : Pair.Value.Portals)
		{
			const uint32 Id = (Pair.Key & 0xffff0000u) | Portal.OtherCell;
			const FAcEnvCell* Other = Block.Find(Id);
			const EPart Part = Candidates.FindRef(Id);
			if (Part < EPart::PositiveX || Part > EPart::PositiveY || !Other || !Pair.Value.AcPos.Equals(Other->AcPos, .02) ||
			    !Pair.Value.AcRot.Equals(Other->AcRot, .001) || !AcChamberFit::Reciprocal(*Other, Pair.Key, Portal, Pair.Value))
			{
				break;
			}
			Seen.Add(Part);
			Mouths.Add(Id);
		}
		if (Seen.Num() != 3)
		{
			continue;
		}
		Accepted.Add(Pair.Key, EPart::Center);
		for (const uint32 Id : Mouths)
		{
			Accepted.Add(Id, Candidates.FindChecked(Id));
			const FAcEnvCell& Mouth = *Block.Find(Id);
			for (const FAcEnvCellPortal& Portal : Mouth.Portals)
			{
				const uint32 OtherId = (Id & 0xffff0000u) | Portal.OtherCell;
				const EPart Exit = Candidates.FindRef(OtherId);
				if (Exit == EPart::Connector || Exit == EPart::Descent)
				{
					const FAcEnvCell& Connector = *Block.Find(OtherId);
					const EPart Direction = Candidates.FindChecked(Id);
					if (AcChamberFit::FitsConnectorFrame(Mouth, PassageToBay(Direction, Exit), Connector) && AcChamberFit::Reciprocal(Connector, Id, Portal, Mouth))
					{
						Accepted.Add(OtherId, Exit);
						Extensions.Add(Id, Direction);
						Extensions.Add(OtherId, Direction);
					}
				}
			}
		}
	}
	for (const TPair<uint32, EPart>& Candidate : Candidates)
	{
		if (Candidate.Value == EPart::GrayStraight || Candidate.Value == EPart::Bend)
		{
			Accepted.Add(Candidate.Key, Candidate.Value);
		}
		else if (Candidate.Value == EPart::Landing) { FitFourWay(Block, Candidates, Candidate.Key, Accepted, JoinedSockets); }
		else if (Candidate.Value == EPart::GrayElbow) { FitGrayElbow(Block, Candidates, Candidate.Key, Accepted); }
	}
	// An independent grade has two native rims. Admit it after the joined
	// fits so a nearby four-way cannot open its lower socket by itself.
	for (const TPair<uint32, EPart>& Candidate : Candidates)
	{
		if (Candidate.Value == EPart::Descent) { Accepted.Add(Candidate.Key, Candidate.Value); }
	}
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBankedMouthTest, "Mattekar.WorldStream.EarthTunnel.Junction.BankedMouth",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBankedMouthTest::RunTest(const FString&)
{
	AcDungeonGeneration::FBlockSnapshot Block;
	TMap<uint32, AcDarkChamber::FTile> Tiles;
	TMap<uint32, EPart> Accepted;
	for (uint16 Id = 0x100; Id <= 0x102; ++Id)
	{
		Block.Cells.Emplace(Id, FAcEnvCell{});
		Accepted.Add(Id, Id == 0x102 ? EPart::GrayStraight : EPart::DarkChamber);
	}
	FAcEnvCell& Hall = Block.Cells[2].Value;
	Hall.AcPos = FVector(10., 0., 0.);
	Hall.AcRot = FRotator(0., 90., 0.).Quaternion();
	for (uint16 Index = 0; Index < 2; ++Index)
	{
		Tiles.Add(0x100 + Index).Gallery = AcDarkChamber::EGallery::OchreBankedRoom;
		FAcEnvCell& Room = Block.Cells[Index].Value;
		Room.AcPos = FVector::ZeroVector;
		Room.AcRot = FQuat::Identity;
		FAcEnvCellPortal& Slice = Room.Portals.AddDefaulted_GetRef();
		Slice.OtherCell = 0x102;
		Slice.bHasBounds = true;
		const double HalfWidth = Index == 0 ? 2.6667 : 2.3393;
		Slice.Min = FVector(5., -HalfWidth, Index == 0 ? 0. : 3.);
		Slice.Max = FVector(5., HalfWidth, Index == 0 ? 3. : 3.75);
		FAcEnvCellPortal& Back = Hall.Portals.AddDefaulted_GetRef();
		Back.OtherCell = 0x100 + Index;
		Back.bHasBounds = true;
		Back.Min = FVector(-2.6667, 5., 0.);
		Back.Max = FVector(2.6667, 5., 3.75);
	}
	Block.Index();
	FMouthCharts Joins, Dark;
	const FMouthCharts Charts = FitChamberMouths(Block, Accepted, {}, Tiles, Joins, Dark);
	TestTrue(TEXT("Wide profile stays out of the narrow arch fit"), Joins.IsEmpty());
	if (!TestEqual(TEXT("Both slices and the passage share stone"), Charts.Num(), 3)) { return false; }
	for (const TPair<uint32, TArray<FTransform>>& Pair : Charts)
	{
		if (!TestEqual(TEXT("Only one contribution per physical end"), Pair.Value.Num(), 1)) { return false; }
		TArray<FProcMeshSection> Levels;
		FProcMeshVertex& Vertex = Levels.AddDefaulted_GetRef().ProcVertexBuffer.AddDefaulted_GetRef();
		Vertex.Position = Pair.Key == 0x102 ? FVector(145., -500., 375.) : FVector(500., -145., 375.);
		Vertex.Normal = -FVector::UpVector;
		AcExcavatedPassageMesh::ApplyMouthCharts(Levels, Pair.Value, Dark.FindRef(Pair.Key));
		TestTrue(TEXT("Rotated ceiling shares its projection"), Vertex.UV2.Equals(FVector2D(1.45, 0.), .001));
		TestTrue(TEXT("Full stone weight at the seam"), Vertex.UV3.Equals(FVector2D(3.75, -1.), .001));
	}

	// A narrow throat ends 50 cm inside the room. The floor beyond
	// it needs the same chart without a second arch displacement.
	FAcEnvCell& Throat = Block.Cells[0].Value;
	FAcEnvCell& Body = Block.Cells[1].Value;
	Body.Portals.Reset();
	Hall.Portals.SetNum(1);
	constexpr double Half = 5. / 3.;
	Throat.Portals[0].Min = FVector(5., -Half, 0.);
	Throat.Portals[0].Max = FVector(5., Half, 3.);
	Hall.Portals[0].Min = FVector(-Half, 5., 0.);
	Hall.Portals[0].Max = FVector(Half, 5., 3.);
	FAcEnvCellPortal& Inside = Throat.Portals.AddDefaulted_GetRef();
	Inside.bHasBounds = true;
	Inside.OtherCell = 0x101;
	Inside.Min = FVector(4.5, -Half, 0.);
	Inside.Max = FVector(4.5, Half, 3.);
	Body.Portals.Add(Inside);
	Body.Portals[0].OtherCell = 0x100;
	TMap<uint32, AcNarrowPassage::FRun> Runs;
	AcNarrowPassage::FRun& Run = Runs.Add(0x102);
	Run.bOchre = true;
	Run.Ends[0].Center = FVector(0., -500., 0.);
	Run.Ends[0].HalfSpan = FVector(Half * 100., 0., 0.);
	Accepted[0x102] = EPart::Narrow;
	Dark.Reset();
	const FMouthCharts NarrowCharts = FitChamberMouths(Block, Accepted, Runs, Tiles, Joins, Dark);
	TestTrue(TEXT("Room shares the throat finish but keeps its own profile"),
		NarrowCharts.Contains(0x101) && Dark.Contains(0x101) && Joins.Contains(0x100) && !Joins.Contains(0x101));
	Body.AcPos.Z += 6.;
	Dark.Reset();
	Joins.Reset();
	TestFalse(TEXT("No chart through to another storey"),
		FitChamberMouths(Block, Accepted, Runs, Tiles, Joins, Dark).Contains(0x101));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOchreCrossingTest, "Mattekar.WorldStream.EarthTunnel.Junction.OchreNetwork",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOchreCrossingTest::RunTest(const FString& Parameters)
{
	// A complete turn or grade may be separated from every other fit by a
	// native room. A partial turn must still keep all its original pieces.
	AcDungeonGeneration::FBlockSnapshot Block;
	TMap<uint32, EPart> Candidates;
	for (const EPart Part : {EPart::Landing, EPart::LandingNorth, EPart::LandingEntry, EPart::LandingSouth,
		EPart::LandingFar, EPart::GrayStraight, EPart::Bend, EPart::Descent,
		EPart::GrayElbow, EPart::Connector, EPart::ElbowNorthMouth})
	{
		const uint32 Id = 0x100 + Block.Cells.Num();
		Block.Cells.Emplace(Id, FAcEnvCell{});
		Candidates.Add(Id, Part);
	}
	Block.Index();
	const auto Link = [&Block](int32 From, int32 To, double Position)
	{
		FAcEnvCellPortal& Door = Block.Cells[From].Value.Portals.AddDefaulted_GetRef();
		Door.OtherCell = 0x100 + To;
		Door.bHasBounds = true;
		Door.Min = FVector(Position, -2., 0.);
		Door.Max = FVector(Position, 2., 3.75);
	};
	for (int32 Mouth = 1; Mouth <= 4; ++Mouth)
	{
		Link(0, Mouth, Mouth);
		Link(Mouth, 0, Mouth);
	}
	Link(1, 5, 5.);
	Link(5, 1, 5.);
	Link(8, 9, 6.);
	Link(9, 8, 6.);
	Link(8, 10, 7.);
	Link(10, 8, 7.);
	const auto Fit = [&]()
	{
		TMap<uint32, EPart> Extensions, Accepted;
		TSet<uint32> Joined;
		FitPassageNetwork(Block, Candidates, Accepted, Extensions, Joined);
		return Accepted;
	};
	const TMap<uint32, EPart> Result = Fit();
	TestEqual(TEXT("Complete rooms fit independently"), Result.Num(), 11);
	TestTrue(TEXT("Standalone grade"), Result.Contains(0x107));
	TestTrue(TEXT("Isolated elbow has both mouths"), Result.Contains(0x108) && Result.Contains(0x109) && Result.Contains(0x10A));
	// Rotate the straight so its local +Y (mesh -Y) faces the crossing's +X.
	Block.Cells[5].Value.AcPos = FVector(10., 0., 0.);
	Block.Cells[5].Value.AcRot = FRotator(0., 90., 0.).Quaternion();
	FAcEnvCellPortal& Back = Block.Cells[5].Value.Portals[0];
	Back.Min = FVector(-2., 5., 0.);
	Back.Max = FVector(2., 5., 3.75);
	const auto IsWarm = [](uint32 Id) { return Id != 0x105; };
	const TMap<uint32, uint8> Ends = FindMixedEnds(Block, Result, IsWarm);
	TestEqual(TEXT("Warm mouth blends at +X"), Ends.FindRef(0x101), uint8(1));
	TestEqual(TEXT("Blend extends through the short mouth into its center"), Ends.FindRef(0x100), uint8(1));
	TestEqual(TEXT("Rotated straight blends at -Y"), Ends.FindRef(0x105), uint8(8));
	TestTrue(TEXT("Same finish stays intact"), FindMixedEnds(Block, Result, [](uint32) { return true; }).IsEmpty());
	TMap<uint32, EPart> Turn = Result;
	Turn[0x105] = EPart::Bend;
	const auto IsGray = [](uint32) { return false; };
	const TMap<uint32, uint8> BendEnds = FindMixedEnds(Block, Turn, IsGray);
	TestTrue(TEXT("Gray bend blends through the rotated junction mouth into its center"),
		BendEnds.FindRef(0x105) == 8 && BendEnds.FindRef(0x101) == 1 && BendEnds.FindRef(0x100) == 1);
	Turn[0x101] = EPart::Descent;
	TestTrue(TEXT("Same-palette grades retain their own rim treatment"), FindMixedEnds(Block, Turn, IsGray).IsEmpty());
	Back.OtherCell = 0;
	TestTrue(TEXT("One-way link cannot mark either end"), FindMixedEnds(Block, Result, IsWarm).IsEmpty());
	Back.OtherCell = 0x101;
	Candidates.Remove(0x104);
	Block.Cells[10].Value.Portals[0].Min.X += 1.;
	const TMap<uint32, EPart> Partial = Fit();
	TestTrue(TEXT("Native neighbor gets no half blend"), FindMixedEnds(Block, Partial, IsWarm).IsEmpty());
	FProcMeshSection Bend;
	FProcMeshVertex Bank;
	Bank.Position = FVector(-500., 248., 105.);
	Bank.Normal = FVector(-1., -1., .17).GetSafeNormal();
	Bank.Tangent = FProcMeshTangent(FVector(1., -1., 0.).GetSafeNormal(), false);
	Bend.ProcVertexBuffer.Add(Bank);
	AcExcavatedPassageMesh::BlendBendNormals(Bend, 8);
	TestTrue(TEXT("The opposite arm retains its shading"), Bend.ProcVertexBuffer[0].Normal.Equals(Bank.Normal));
	AcExcavatedPassageMesh::BlendBendNormals(Bend, 2);
	const FProcMeshVertex& JoinedBank = Bend.ProcVertexBuffer[0];
	TestTrue(TEXT("Bend meets the straight bank without moving the rim"), JoinedBank.Position.Equals(Bank.Position) &&
		FMath::Abs(JoinedBank.Normal.X) < .01 && JoinedBank.Normal.Y < -.95 && JoinedBank.Normal.Z > .1);
	TestEqual(TEXT("Only the three independent runs remain"), Partial.Num(), 3);
	TestFalse(TEXT("Incomplete crossing"), Partial.Contains(0x100));
	TestFalse(TEXT("Mismatched elbow opening"), Partial.Contains(0x108));
	return true;
}
#endif

static TMap<uint32, TArray<FVector>> FindFittedEnds(const AcDungeonGeneration::FBlockSnapshot& Block,
	const TMap<uint32, EPart>& Accepted, const TMap<uint32, EPart>& WarmCandidates)
{
	// Fitted earth mouths have a rounded outline inside the native opening.
	// Only bridge an actual shared end, never an internal cell partition.
	TMap<uint32, TArray<FVector>> FittedEnds;
	for (const TPair<uint32, EPart>& Pair : Accepted)
	{
		const uint32 Id = Pair.Key;
		if (!WarmCandidates.Contains(Id)) { continue; }
		const FAcEnvCell& Cell = *Block.Find(Id);
		for (const FAcEnvCellPortal& Link : Cell.Portals)
		{
			const uint32 OtherId = (Id & 0xffff0000u) | Link.OtherCell;
			if (Accepted.Contains(OtherId) || !Link.bHasBounds || !Link.bEarthOpening) { continue; }
			const FAcEnvCell* Other = Block.Find(OtherId);
			if (!Other || !AcEarthTunnel::IsStyled(*Other) || !AcChamberFit::Reciprocal(*Other, Id, Link, Cell) ||
				!AcEarthTunnel::HasMatchingEarthOpening(Cell, Link, *Other)) { continue; }
			FVector End = (Link.Min + Link.Max) * FVector(50., -50., 0.);
			End.Z = Link.Min.Z * 100.;
			if (FMath::IsNearlyEqual(End.Size2D(), 500., .1))
			{
				FittedEnds.FindOrAdd(Id).AddUnique(End.GridSnap(.05));
			}
		}
	}
	return FittedEnds;
}

// A vaulted bay and its returns share one frame. Carry a passage chart
// across the whole bay and only round a socket when both lips agree.
static void FitVaultedChambers(const AcDungeonGeneration::FBlockSnapshot& Block, TMap<uint32, EPart>& Accepted,
	TMap<uint32, AcNarrowPassage::FRun>& Narrow, TMap<uint32, AcVaultedChamber::FRoom>& Vaults,
	FMouthCharts& Mouths, FMouthCharts& DarkCharts, const TMap<uint32, AcDarkChamber::FTile>& DarkTiles,
	FMouthCharts& DarkJoins)
{
	for (const TPair<uint32, FAcEnvCell>& Pair : Block.Cells)
	{
		const uint32 Base = Pair.Key & 0xffff0000u;
		const auto FindCell = [&](uint16 Index) { return Block.Find(Base | Index); };
		AcVaultedChamber::FRoom Room;
		if (!AcVaultedChamber::Measure(Pair.Value, FindCell, Room)) { continue; }
		Room.Members.Add(static_cast<uint16>(Pair.Key));
		for (const uint16 Member : Room.Members)
		{
			const FAcEnvCell& Return = *FindCell(Member);
			if ((Return.ShapeKey & 0xffff) < 2) { continue; }
			for (const FAcEnvCellPortal& Link : Return.Portals)
			{
				const uint32 OtherId = Base | Link.OtherCell;
				// A short return can open straight into the larger chamber.
				// Both use the larger chamber's frame, with no intervening run.
				const AcDarkChamber::FTile* OtherRoom = DarkTiles.Find(OtherId);
				if (OtherRoom && OtherRoom->IsOchre() && Room.bOchre && Return.Portals.Num() == 2)
				{
					const FAcEnvCell& Wall = *Block.Find(OtherId);
					for (const FAcEnvCellPortal& Back : Wall.Portals)
					{
						FTransform Large = FTransform::Identity, Small = FTransform::Identity;
						if (Back.OtherCell != Member ||
							!AcExcavatedPassageMesh::FindMouthFrames(OtherId, Wall, Back, Return, Large, Small)) { continue; }
						Room.Flared |= AcVaultedChamber::DoorBit(Small.InverseTransformPosition(FVector::ZeroVector));
						DarkJoins.FindOrAdd(OtherId).Add(Large);
						Mouths.FindOrAdd(OtherId).Add(Large);
						for (const uint16 Piece : Room.Members) { Mouths.FindOrAdd(Base | Piece).Add(Small); }
						break;
					}
					continue;
				}
				AcNarrowPassage::FRun* Run = Narrow.Find(OtherId);
				if (!Run || Run->bOchre != Room.bOchre || Run->EndWall.Recess > 0. || Return.Portals.Num() != 2) { continue; }
				FTransform Door = FTransform::Identity, Hall = FTransform::Identity;
				if (!AcExcavatedPassageMesh::FindMouthFrames(Base | Member, Return, Link, *FindCell(Link.OtherCell), Door, Hall))
				{
					continue;
				}
				for (int32 Index = 0; Index < Run->Count; ++Index)
				{
					AcNarrowPassage::FOpening& End = Run->Ends[Index];
					if (!Hall.TransformPosition(End.Center).IsNearlyZero(.02) ||
						!Hall.TransformVectorNoScale(End.HalfSpan).GetAbs().Equals(FVector(500. / 3., 0., 0.), .02)) { continue; }
					End.bJoined = true;
					Room.Joined |= AcVaultedChamber::DoorBit(Door.InverseTransformPosition(FVector::ZeroVector));
					Mouths.FindOrAdd(OtherId).Add(Hall);
					if (!Room.bOchre) { DarkCharts.FindOrAdd(OtherId).Add(Hall); }
					for (const uint16 Piece : Room.Members)
					{
						Mouths.FindOrAdd(Base | Piece).Add(Door);
						if (!Room.bOchre) { DarkCharts.FindOrAdd(Base | Piece).Add(Door); }
					}
					break;
				}
			}
		}
		for (const uint16 Piece : Room.Members)
		{
			Accepted.Add(Base | Piece, EPart::VaultedChamber);
			Vaults.Add(Base | Piece, Room);
		}
	}
}

static void FitNarrowPassages(const AcDungeonGeneration::FBlockSnapshot& Block,
	TMap<uint32, AcNarrowPassage::FRun>& Narrow, TMap<uint32, EPart>& Accepted)
{
	for (TPair<uint32, AcNarrowPassage::FRun>& Pair : Narrow)
	{
		Accepted.Add(Pair.Key, EPart::Narrow);
		const FAcEnvCell& Cell = *Block.Find(Pair.Key);
		const FVector ToMeters(.01, -.01, .01);
		for (int32 End = 0; End < Pair.Value.Count; ++End)
		{
			const uint32 Neighbor = (Pair.Key & 0xffff0000u) | Cell.Portals[End].OtherCell;
			const AcNarrowPassage::FRun* Next = Narrow.Find(Neighbor);
			if (!Next) { continue; }
			const FAcEnvCell& Other = *Block.Find(Neighbor);
			AcNarrowPassage::FOpening& Opening = Pair.Value.Ends[End];
			const FVector Center = Cell.AcPos + Cell.AcRot.RotateVector(Opening.Center * ToMeters);
			const FVector Span = Cell.AcRot.RotateVector(Opening.HalfSpan * ToMeters);
			for (int32 Back = 0; Back < Next->Count; ++Back)
			{
				if (Other.Portals[Back].OtherCell != (Pair.Key & 0xffffu)) { continue; }
				const AcNarrowPassage::FOpening& Target = Next->Ends[Back];
				const FVector OtherSpan = Other.AcRot.RotateVector(Target.HalfSpan * ToMeters);
				if (Center.Equals(Other.AcPos + Other.AcRot.RotateVector(Target.Center * ToMeters), .002) &&
					(Span.Equals(OtherSpan, .002) || Span.Equals(-OtherSpan, .002)))
				{
					Opening.bJoined = true;
				}
			}
		}
	}
}

static void WriteChamberKey(AcDungeonGeneration::FKeyWriter& Writer, const AcDarkChamber::FTile& Tile)
{
	const FVector Origin = Tile.Frame.GetTranslation();
	Writer.Word(FMath::RoundToInt(Origin.X));
	Writer.Word(FMath::RoundToInt(Origin.Y));
	Writer.Word(FMath::RoundToInt(Origin.Z));
	Writer.Word(FMath::RoundToInt(Tile.Frame.Rotator().Yaw));
	Writer.Word(Tile.OpenSides);
	Writer.Word(Tile.bTallOctagon ? 1u : 0u);
	Writer.Word(Tile.bDroppedCenter ? 1u : 0u);
	Writer.Word(static_cast<uint32>(Tile.Gallery));
	Writer.Word(Tile.WallFixtures.Num());
	for (const AcDarkChamber::FWallFixture& Fixture : Tile.WallFixtures)
	{
		Writer.Vector(Fixture.Plate);
		Writer.Vector(Fixture.Normal);
		Writer.Number(Fixture.Scale);
	}
	AcDarkChamber::WriteThinWallsKey(Writer, Tile);
	if (Tile.IsBankedRoom())
	{
		Writer.Word(Tile.bPinnedPortals ? 1u : 0u);
		Writer.Word(Tile.bIronBank ? 1u : 0u);
		Writer.Word(Tile.bMineThroat ? 1u : 0u);
		Writer.Word(Tile.WalkFolds.Num());
		for (const AcDarkChamber::FWalkFold& Fold : Tile.WalkFolds)
		{
			Writer.Vector(Fold.Start);
			Writer.Vector(Fold.End);
			Writer.Vector(Fold.Normal);
			Writer.Word(Fold.bBankFoot ? 1u : 0u);
		}
		Writer.Word(Tile.Ledges.Num());
		for (const AcDarkChamber::FLedge& Ledge : Tile.Ledges)
		{
			Writer.Vector(Ledge.Center);
			Writer.Vector(Ledge.Outward);
			Writer.Word(FMath::RoundToInt(Ledge.HalfWidth));
			Writer.Word(Ledge.bCeiling ? 1u : 0u);
		}
	}
	if (Tile.IsFlatRoom())
	{
		Writer.Word(FMath::RoundToInt(Tile.FlatCrown));
	}
	if (Tile.IsFlatRoom() || Tile.IsBankedRoom())
	{
		Writer.Word(Tile.LowerLids.Num());
		for (const FVector& Lid : Tile.LowerLids) { Writer.Vector(Lid); }
	}
	if (Tile.UsesPassageChart())
	{
		Writer.Vector(Tile.PassageChart.GetTranslation());
		Writer.Word(FMath::RoundToInt(Tile.PassageChart.Rotator().Yaw));
	}
	Writer.Word(Tile.bFlooded ? 1u : 0u);
	Writer.Word(Tile.ReflectedPools.Num());
	for (const FVector& Pool : Tile.ReflectedPools) { Writer.Vector(Pool); }
	if (Tile.IsGallery())
	{
		Writer.Word(Tile.Panels.Num());
		for (const AcDarkChamber::FPanel& Panel : Tile.Panels)
		{
			Writer.Vector(Panel.Base);
			Writer.Vector(Panel.Normal);
			Writer.Word(FMath::RoundToInt(Panel.Height));
			Writer.Word(Panel.bDoor ? 1u : 0u);
			if (Tile.IsBankedRoom()) { Writer.Word(FMath::RoundToInt(Panel.HalfWidth)); }
			if (Panel.bDoor && (Tile.IsMine() || Tile.IsFlatRoom()))
			{
				Writer.Word(FMath::RoundToInt(Panel.HalfWidth));
				Writer.Word(FMath::RoundToInt(Panel.DoorHeight));
			}
		}
	}
	if (Tile.IsOchre() || Tile.IsBankedRoom())
	{
		Writer.Word(Tile.Exits.Num());
		for (const FVector& Exit : Tile.Exits)
		{
			Writer.Word(FMath::RoundToInt(Exit.X));
			Writer.Word(FMath::RoundToInt(Exit.Y));
			if (Tile.IsBankedRoom()) { Writer.Word(FMath::RoundToInt(Exit.Z)); }
		}
	}
}

static void FitGalleries(const AcDungeonGeneration::FBlockSnapshot& Block, uint32 CellId,
	const FAcEnvCell& Cell, TMap<uint32, AcDarkChamber::FTile>& OutTiles)
{
	const auto FindCell = [&Block](uint32 Id) { return Block.Find(Id); };
	if (AcDarkChamber::IsBridgeDeck(Cell) && !OutTiles.Contains(CellId))
	{
		AcDarkChamber::MeasureRavine(CellId, FindCell, OutTiles);
	}
	if (AcDarkChamber::IsMineSeed(Cell) && !OutTiles.Contains(CellId))
	{
		AcDarkChamber::MeasureMine(CellId, FindCell, OutTiles);
	}
	if ((AcDarkChamber::IsGallerySeed(Cell) || AcDarkChamber::IsLowEntrance(Cell)) && !OutTiles.Contains(CellId))
	{
		AcDarkChamber::MeasureGallery(CellId, FindCell, OutTiles);
	}
}

static const TCHAR* ChamberMaterial(const AcDarkChamber::FTile* Tile)
{
	if (Tile && Tile->Gallery == AcDarkChamber::EGallery::MineRock)
	{
		return TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/Mines/M_MineRock");
	}
	if (Tile && Tile->UsesPoolLight())
	{
		return TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/EarthTunnel/CutEarth/M_FloodedChamber");
	}
	if (Tile && Tile->bIronBank)
	{
		return TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/EarthTunnel/CutEarth/M_IronBank");
	}
	return TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/EarthTunnel/CutEarth/M_DarkChamber");
}

static TMap<uint32, uint32> FindCrownVariants(const AcDungeonGeneration::FBlockSnapshot& Block,
	TConstArrayView<uint32> Cells, const TMap<uint32, EPart>& Accepted)
{
	// One ledge can span the center and a mouth. Both must pick the
	// same cut, even when they use different wall-foot scatter.
	TMap<uint32, uint32> CrownVariants;
	for (const uint32 Id : Cells)
	{
		const EPart Part = Accepted.FindChecked(Id);
		if (Part == EPart::Center || Part == EPart::Landing)
		{
			const uint32 Variant = Id & 3u;
			CrownVariants.Add(Id, Variant);
			for (const FAcEnvCellPortal& Portal : Block.Find(Id)->Portals)
			{
				CrownVariants.Add((Id & 0xffff0000u) | Portal.OtherCell, Variant);
			}
		}
	}
	return CrownVariants;
}

static void WriteGradeKey(AcDungeonGeneration::FKeyWriter& Writer, const FGradeFit* Grade)
{
	Writer.Word(Grade ? Grade->Ends.Num() : 0);
	if (Grade)
	{
		Writer.Word(Grade->FlightIndex);
		for (const AcExcavatedPassageMesh::FGradeEnd& End : Grade->Ends)
		{
			Writer.Word(PassageEndBit(End.Rim / FVector(100., -100., 100.)) |
				(End.bLower ? 16u : 0u) | (End.bContinuous ? 32u : 0u));
		}
	}
}

static AcDungeonGeneration::FGeneratedBlock GeneratePassages(const AcDungeonGeneration::FBlockSnapshot& Block,
                                                             AcDungeonRecipeGenerator::FSession& Session)
{
	using namespace AcDungeonRecipeGenerator;
	TMap<uint32, EPart> Candidates, WarmCandidates, Accepted;
	TMap<uint32, AcNarrowPassage::FRun> Narrow;
	TMap<uint32, AcDarkChamber::FTile> DarkTiles;
	TMap<uint32, int32> ChamberFrames;
	TMap<uint32, uint32> ChamberOwners;
	TMap<uint32, AcExcavatedPassageMesh::FChamberDoors> ChamberDoors;
	TMap<uint32, EPart> Extensions;
	TSet<uint32> JoinedSockets;
	AcDarkChamber::FChamberSurvey ChamberSurvey;
	for (const TPair<uint32, FAcEnvCell>& Pair : Block.Cells)
	{
		const uint32 BlockId = Pair.Key & 0xffff0000u;
		if (AcDarkChamber::IsCenter(Pair.Value))
		{
			AcDarkChamber::Measure(Block, Pair.Key, DarkTiles);
		}
		const auto FindPart = [&Block, BlockId](uint16 Index) { return Block.Find(BlockId | Index); };
		AcDarkChamber::FTile Passage;
		if (AcDarkChamber::MeasureWidePassage(Pair.Value, FindPart, Passage) ||
			AcDarkChamber::MeasureShaftHall(Pair.Value, FindPart, Passage) ||
			ChamberSurvey.MeasureFlatRoom(Pair.Value, FindPart, Passage) ||
			ChamberSurvey.MeasureBankedRoom(Pair.Value, FindPart, Passage) ||
			ChamberSurvey.MeasureConnectedRoom(Pair.Value, FindPart, Passage))
		{
			DarkTiles.Add(Pair.Key, MoveTemp(Passage));
			continue;
		}
		FitGalleries(Block, Pair.Key, Pair.Value, DarkTiles);
		AcEarthDoorReducer::FPassage Reducer;
		if (Pair.Value.ShapeKey == 0x017F0000 && AcEarthDoorReducer::Measure(Pair.Key & 0xffffu, FindPart, Reducer))
		{
			// The sculpted Academy arch seats into the fitted broad mouth.
			// Keep its whole taper together, including both side wedges.
			const FAcEnvCell& Mouth = *FindPart(Reducer.Mouth);
			if (Reducer.bOchre && Mouth.Portals.ContainsByPredicate([&](const FAcEnvCellPortal& Portal)
				{ return AcEarthTunnel::HasPlasterBoundary(Mouth, Portal, FindPart); })) { continue; }
			const auto AcceptReducer = [&](uint32 Id)
			{
				Accepted.Add(Id, EPart::Reducer);
				if (Reducer.bOchre) { WarmCandidates.Add(Id, EPart::Reducer); }
			};
			AcceptReducer(Pair.Key);
			AcceptReducer(BlockId | Reducer.Mouth);
			for (const uint16 Bank : Reducer.Banks) { AcceptReducer(BlockId | Bank); }
			continue;
		}
		AcNarrowPassage::FRun Run;
		if (AcNarrowPassage::Measure(Pair.Value, Run))
		{
			Narrow.Add(Pair.Key, Run);
			continue;
		}
		// The large chamber uses the same entrance shape with different stone.
		if (Pair.Value.ShapeKey == 0x01EC0000 && AcChamberFit::HasOchreCorner(Pair.Value))
		{
			FitSmallChamber(Block, Pair.Key, Accepted, ChamberFrames, ChamberDoors);
			continue;
		}
		if (AcChamberFit::IsSideChamberCenter(Pair.Value))
		{
			TMap<uint32, int32> Found;
			if (const uint8 Doors = AcChamberFit::MeasureSideChamber(Pair.Key, [&Block](uint32 Id) { return Block.Find(Id); }, Found))
			{
				for (const TPair<uint32, int32>& Member : Found)
				{
					Accepted.Add(Member.Key, EPart::ChamberBody);
					ChamberFrames.Add(Member.Key, Member.Value);
					ChamberDoors.Add(Member.Key, AcExcavatedPassageMesh::FChamberDoors{0, Doors});
				}
			}
			continue;
		}
		const FPassageProfile& Entry = ChamberProfiles[0];
		if (Pair.Value.Surfaces.Contains(0x080003B8u) && Pair.Value.Surfaces.Contains(0x0800017Bu) &&
			AcEnvCellProfile::Matches(Pair.Value, Entry.Faces, Entry.Bounds, Entry.Openings))
		{
			FitChamberApproach(Block, Pair.Key, Accepted, ChamberFrames, ChamberOwners);
		}
		if (Pair.Value.Surfaces.Contains(0x08000247u))
		{
			const EPart Kind = IdentifyPassage(Pair.Value, PassageProfiles(true));
			// The existing crossing owns all five pieces together, including
			// its fitted plaster surrounds and moss transitions. Leave its
			// center out of the fit so no mouth can start a partial replacement.
			const auto FindCell = [&Block, Id = Pair.Key](uint16 Index)
			{
				return Block.Find((Id & 0xffff0000u) | Index);
			};
			if (Kind == EPart::Landing && AcEarthCrossing::IsSupportedLayout(Pair.Value, FindCell)) { continue; }
			if (Kind == EPart::GrayStraight && AcEarthTunnel::IsPlasterPassage(Pair.Value, FindCell)) { continue; }
			if ((Kind == EPart::ElbowNorthMouth || Kind == EPart::Connector) &&
				Pair.Value.Portals.ContainsByPredicate([&](const FAcEnvCellPortal& Portal)
			{
				const FAcEnvCell* Other = FindCell(Portal.OtherCell);
				return Other && AcEarthTunnel::HasMossBoundary(Pair.Value, Portal, *Other);
			})) { continue; }
			if (Kind != EPart::None) { WarmCandidates.Add(Pair.Key, Kind); }
		}
		else if (Pair.Value.Surfaces.Contains(0x080003B8u))
		{
			const EPart Kind = IdentifyPassage(Pair.Value, PassageProfiles(false));
			if (Kind != EPart::None) { Candidates.Add(Pair.Key, Kind); }
		}
	}
	FitPassageNetwork(Block, Candidates, Accepted, Extensions, JoinedSockets);
	// Apply the same geometric requirements to isolated ochre rooms. Keep
	// membership separate so a joint can never borrow another finish's arm.
	TMap<uint32, EPart> Ochre;
	FitPassageNetwork(Block, WarmCandidates, Ochre, Extensions, JoinedSockets);
	Accepted.Append(MoveTemp(Ochre));
	FitNarrowPassages(Block, Narrow, Accepted);
	AcDarkChamber::CenterWidePassageCharts(DarkTiles);
	AcDarkChamber::FitWallFixtures(Block, DarkTiles);
	AcDarkChamber::FitThinWalls(Block, DarkTiles);
	for (const TPair<uint32, AcDarkChamber::FTile>& Tile : DarkTiles)
	{
		Accepted.Add(Tile.Key, EPart::DarkChamber);
	}
	FMouthCharts DarkJoins;
	FMouthCharts DarkCharts;
	FMouthCharts Mouths = FitChamberMouths(Block, Accepted, Narrow, DarkTiles, DarkJoins, DarkCharts);
	TMap<uint32, AcVaultedChamber::FRoom> Vaults;
	FitVaultedChambers(Block, Accepted, Narrow, Vaults, Mouths, DarkCharts, DarkTiles, DarkJoins);
	const auto IsWarm = [&](uint32 Id)
	{
		if (const AcVaultedChamber::FRoom* Room = Vaults.Find(Id)) { return Room->bOchre; }
		const AcNarrowPassage::FRun* Run = Narrow.Find(Id);
		return Run ? Run->bOchre : WarmCandidates.Contains(Id);
	};
	const TMap<uint32, uint8> MixedEnds = FindMixedEnds(Block, Accepted, IsWarm);
	TMap<uint32, TArray<AcExcavatedPassageMesh::FRoofTile>> Roofs;
	for (const TPair<uint32, int32>& Member : ChamberFrames)
	{
		const FTransform Frame = AcChamberFit::ChamberFrame(Member.Value);
		if (Frame.GetTranslation().Z > 0. && !ChamberDoors.Contains(Member.Key))
		{
			Roofs.FindOrAdd(ChamberOwners.FindChecked(Member.Key)).Add({Block.Find(Member.Key), Frame});
		}
	}
	TArray<uint32> Cells;
	Accepted.GetKeys(Cells);
	Cells.Sort();
	const TMap<uint32, uint32> CrownVariants = FindCrownVariants(Block, Cells, Accepted);
	const TMap<uint32, TArray<FVector>> FittedEnds = FindFittedEnds(Block, Accepted, WarmCandidates);
	const TMap<uint32, FGradeFit> GradeFits = AcChamberFit::FindGradeFits(Block, Accepted, JoinedSockets);
	TArray<TArray<AcEarthPillars::FSupport>> Pillars;
	TMap<uint32, AcMineShoring::FRun> Shoring;
	TArray<FSHAHash> Keys;
	// Break up repeating banks in adjacent halls while keeping the fitted set bounded.
	const auto RockfallVariant = [&Accepted](uint32 Id) -> uint32
	{
		const EPart Part = Accepted.FindChecked(Id);
		return Part == EPart::Bend || Part >= EPart::DarkChamber ? 0u : (HashCombineFast(Id, Id >> 8) & 3u);
	};
	for (const uint32 Id : Cells)
	{
		const FAcEnvCell& Cell = *Block.Find(Id);
		AcDungeonGeneration::FKeyWriter Writer;
		Writer.Word(Cell.ShapeKey);
		Writer.Word(static_cast<uint32>(Accepted[Id]));
		Writer.Word(RockfallVariant(Id));
		Writer.Word(CrownVariants.FindRef(Id));
		Writer.Word(MixedEnds.FindRef(Id));
		Writer.Word(static_cast<uint32>(Extensions.FindRef(Id)));
		Writer.Word(JoinedSockets.Contains(Id) ? 1u : 0u);
		WriteGradeKey(Writer, GradeFits.Find(Id));
		Pillars.Add(AcEarthPillars::Collect(Cell, Writer));
		AcMineShoring::Fit(Block, Cell, Id, DarkTiles.Find(Id), Writer, Shoring);
		const TArray<FVector>* Ends = FittedEnds.Find(Id);
		Writer.Word(Ends ? Ends->Num() : 0);
		if (Ends)
		{
			for (const FVector& End : *Ends)
			{
				Writer.Word(FMath::RoundToInt(End.X));
				Writer.Word(FMath::RoundToInt(End.Y));
				Writer.Word(FMath::RoundToInt(End.Z));
			}
		}
		if (const AcNarrowPassage::FRun* Run = Narrow.Find(Id))
		{
			for (int32 End = 0; End < Run->Count; ++End)
			{
				const AcNarrowPassage::FOpening& Opening = Run->Ends[End];
				Writer.Word(Opening.bJoined ? 1u : 0u);
				Writer.Word(FMath::RoundToInt(Opening.Center.X * 20.));
				Writer.Word(FMath::RoundToInt(Opening.Center.Y * 20.));
			}
		}
		if (const AcVaultedChamber::FRoom* Room = Vaults.Find(Id))
		{
			Writer.Word(Room->Doors);
			Writer.Word(Room->Joined);
			Writer.Word(Room->Flared);
			Writer.Word(Room->Variant);
		}
		if (const AcDarkChamber::FTile* Tile = DarkTiles.Find(Id)) { WriteChamberKey(Writer, *Tile); }
		if (const int32* Key = ChamberFrames.Find(Id))
		{
			Writer.Word(*Key);
			const AcExcavatedPassageMesh::FChamberDoors Doors = ChamberDoors.FindRef(Id);
			Writer.Word(Doors.Corners);
			Writer.Word(Doors.Sides);
		}
		const TArray<FTransform>* Charts = Mouths.Find(Id);
		Writer.Word(Charts ? Charts->Num() : 0);
		if (Charts)
		{
			const TArray<FTransform>* Joined = DarkCharts.Find(Id);
			for (const FTransform& Chart : *Charts)
			{
				Writer.Word(Joined && Joined->ContainsByPredicate([&](const FTransform& Join) { return Chart.Equals(Join); }) ? 1u : 0u);
				const FVector Origin = Chart.GetTranslation();
				Writer.Word(static_cast<uint32>(FMath::RoundToInt(Origin.X * 20.)));
				Writer.Word(static_cast<uint32>(FMath::RoundToInt(Origin.Y * 20.)));
				Writer.Word(static_cast<uint32>(FMath::RoundToInt(Origin.Z * 20.)));
				Writer.Word(static_cast<uint32>(FMath::RoundToInt(Chart.Rotator().Yaw)));
			}
		}
		for (const uint32 Finish : Cell.Surfaces) { Writer.Word(Finish); }
		Keys.Add(Writer.Finish());
	}
	TArray<FSectionsPtr> NewLevels, NewDetails;
	NewLevels.SetNum(Cells.Num());
	NewDetails.SetNum(Cells.Num());
	const auto Fits = AcDungeonGeneration::FitDistinct(Session, Keys, [&](int32 Index) {
		const EPart Part = Accepted.FindChecked(Cells[Index]);
		using AcExcavatedPassageMesh::ELowerFit;
		const bool bJoined = JoinedSockets.Contains(Cells[Index]);
		const bool bBend = Part == EPart::Bend;
		const AcNarrowPassage::FRun* Run = Narrow.Find(Cells[Index]);
		const bool bWarm = IsWarm(Cells[Index]);
		const bool bDescent = Part == EPart::Descent;
		const bool bConnector = Part == EPart::Connector || bDescent;
		ELowerFit LowerFit = ELowerFit::None;
		const TCHAR* Name = bWarm ? TEXT("warm_junction") : TEXT("gray_junction");
		const bool bChamber = Part == EPart::ChamberBody;
		const bool bDark = Part == EPart::DarkChamber;
		const bool bVault = Part == EPart::VaultedChamber;
		const bool bApron = Part >= EPart::ChamberEntry && Part < EPart::ChamberBody;
		if (Run && Run->Count == 1) { Name = bWarm ? TEXT("warm_end") : TEXT("gray_end"); }
		else if (Run) { Name = bWarm ? TEXT("warm_narrow") : TEXT("gray_narrow"); }
		else if (bChamber) { Name = TEXT("excavated_chamber"); }
		else if (bDark) { Name = TEXT("dark_chamber"); }
		else if (bVault) { Name = bWarm ? TEXT("warm_vault") : TEXT("gray_vault"); }
		else if (bApron) { Name = TEXT("chamber_approach"); }
		else if (Part == EPart::Reducer)
		{
			LowerFit = ELowerFit::Reducer;
			Name = bWarm ? TEXT("warm_reducer") : TEXT("gray_reducer");
		}
		else if (Part >= EPart::Landing)
		{
			LowerFit = bJoined ? ELowerFit::Landing : ELowerFit::Crossing;
			Name = bWarm ? TEXT("warm_crossing") : bJoined ? TEXT("gray_landing") : TEXT("gray_crossing");
		}
		else if (Part == EPart::GrayElbow || Part == EPart::ElbowToConnector)
		{
			LowerFit = Part == EPart::GrayElbow ? ELowerFit::Elbow : ELowerFit::ElbowToConnector;
			Name = bWarm ? TEXT("warm_elbow") : TEXT("gray_elbow");
		}
		else if (Part == EPart::GrayStraight)
		{
			LowerFit = ELowerFit::Straight;
			Name = bWarm ? TEXT("warm_straight") : TEXT("gray_straight");
		}
		else if (bDescent)
		{
			LowerFit = !Extensions.Contains(Cells[Index]) ? ELowerFit::Straight : bJoined ? ELowerFit::Ramp : ELowerFit::None;
			Name = bWarm ? TEXT("warm_descent") : TEXT("gray_descent");
		}
		else if (bBend) { Name = bWarm ? TEXT("warm_passage") : TEXT("gray_bend"); }
		else if (bConnector) { Name = bWarm ? TEXT("warm_connector") : TEXT("gray_connector"); }
		const EPart Direction = Extensions.FindRef(Cells[Index]);
		const FTransform Frame = bConnector ? PassageToBay(Direction, Part) : FTransform::Identity;
		const TSharedRef<FJsonObject> Piece = MakeShared<FJsonObject>();
		Piece->SetStringField(TEXT("name"), Name);
		Piece->SetStringField(TEXT("material"), bDark || (bVault && !bWarm) ? ChamberMaterial(DarkTiles.Find(Cells[Index])) :
			bChamber || bVault ? TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/EarthTunnel/CutEarth/M_ChamberEarth") :
			bApron ? TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/EarthTunnel/M_MossTransition") :
			AcEarthTunnel::PassageMaterial);
		Piece->SetBoolField(TEXT("untraced"), bApron);
		Piece->SetBoolField(TEXT("architecture"), !bApron);
		Piece->SetBoolField(TEXT("retain_source"), true);
		Piece->SetArrayField(TEXT("swaps_cm"), {MakeShared<FJsonValueNumber>(1800.), MakeShared<FJsonValueNumber>(3600.)});
		const TSharedRef<FJsonObject> Record = MakeShared<FJsonObject>();
		TArray<TSharedPtr<FJsonValue>> Pieces{MakeShared<FJsonValueObject>(Piece)};
		Record->SetBoolField(TEXT("replace_source"), !bApron);
		Record->SetBoolField(TEXT("warm"), bWarm);
		Record->SetNumberField(TEXT("mixed_ends"), MixedEnds.FindRef(Cells[Index]));
		Record->SetBoolField(TEXT("authored_finish"), bChamber || bDark || bVault);
		Record->SetBoolField(TEXT("deep_gallery"), bDark && DarkTiles.FindChecked(Cells[Index]).Gallery == AcDarkChamber::EGallery::Deep);
		Record->SetBoolField(TEXT("flat_room"), bDark && DarkTiles.FindChecked(Cells[Index]).IsFlatRoom());
		const FTransform ApproachFrame = Part == EPart::ChamberBank ? FTransform(FVector(0., 1000., 0.)) :
			Part == EPart::ChamberFloor ? FTransform(FRotator(0., -90., 0.), FVector(1000., 1000., 0.)) : FTransform::Identity;
		const FAcEnvCell& Cell = *Block.Find(Cells[Index]);
		TConstArrayView<FTransform> Openings;
		if (const TArray<FTransform>* Joined = DarkJoins.Find(Cells[Index])) { Openings = *Joined; }
		TArray<FProcMeshSection> Levels = bVault ? AcVaultedChamber::Build(Cell, Vaults.FindChecked(Cells[Index])) :
			bDark ? AcDarkChamber::Build(Cell, DarkTiles.FindChecked(Cells[Index]), Openings) :
			Run ? AcNarrowPassage::Build(*Run, RockfallVariant(Cells[Index]), Openings) : bChamber ?
			AcExcavatedPassageMesh::BuildChamber(Cell, AcChamberFit::ChamberFrame(ChamberFrames.FindChecked(Cells[Index])),
				ChamberDoors.FindRef(Cells[Index])) : bApron ?
			AcExcavatedPassageMesh::BuildApproach(Cell, ApproachFrame) :
			AcExcavatedPassageMesh::Build(Cell, bBend, Direction != EPart::None ? &Frame : nullptr, bDescent, LowerFit,
				RockfallVariant(Cells[Index]), CrownVariants.FindRef(Cells[Index]));
		if (bBend && MixedEnds.Contains(Cells[Index]))
		{
			for (FProcMeshSection& Level : Levels)
			{
				AcExcavatedPassageMesh::BlendBendNormals(Level, MixedEnds.FindChecked(Cells[Index]));
			}
		}
		if (const FGradeFit* Grade = GradeFits.Find(Cells[Index]))
		{
			for (FProcMeshSection& Level : Levels)
			{
				AcExcavatedPassageMesh::BlendGradeEnds(Level, Grade->Ends, bDescent, Grade->FlightIndex);
			}
		}
		if (const TArray<FVector>* Ends = FittedEnds.Find(Cells[Index]))
		{
			for (FProcMeshSection& Level : Levels)
			{
				for (const FVector& End : *Ends) { AcExcavatedPassageMesh::JoinFittedEnd(Level, End); }
			}
		}
		if (const TArray<FTransform>* Charts = Mouths.Find(Cells[Index]))
		{
			Openings = {};
			if (const TArray<FTransform>* Dark = DarkCharts.Find(Cells[Index])) { Openings = *Dark; }
			AcExcavatedPassageMesh::ApplyMouthCharts(Levels, *Charts, Openings);
		}
		NewLevels[Index] = MakeShared<const TArray<FProcMeshSection>>(MoveTemp(Levels));
		const TSharedRef<FPlacementFit> Fit = MakeShared<FPlacementFit>();
		Fit->MemberRecords.Add(Record);
		Fit->Sections.Add(&Piece.Get(), NewLevels[Index]);
		TArray<FProcMeshSection> Detail;
		if (bChamber)
		{
			const uint32 Id = Cells[Index];
			const FTransform RoomFrame = AcChamberFit::ChamberFrame(ChamberFrames.FindChecked(Id));
			if (RoomFrame.GetTranslation().Z > 0. && !ChamberDoors.Contains(Id))
			{
				const auto& Roof = Roofs.FindChecked(ChamberOwners.FindChecked(Id));
				Detail = AcExcavatedPassageMesh::BuildChamberRoots(Roof, RoomFrame);
			}
		}
		else if (!Pillars[Index].IsEmpty()) { Detail = AcEarthPillars::Build(Pillars[Index]); }
		if (!Detail.IsEmpty() && !Detail[0].ProcIndexBuffer.IsEmpty())
		{
			const TSharedRef<FJsonObject> Addition = MakeShared<FJsonObject>();
			Addition->SetStringField(TEXT("name"), bChamber ? TEXT("chamber_roots") : TEXT("earth_pillars"));
			Addition->SetStringField(TEXT("material"), bChamber ?
				TEXT("/Game/Mattekar/Rendition/WorldArt/TemperateCorner/M_BentEvergreenBark") : AcEarthTunnel::PassageMaterial);
			Addition->SetBoolField(TEXT("untraced"), true);
			Addition->SetBoolField(TEXT("architecture"), !bChamber);
			Addition->SetArrayField(TEXT("swaps_cm"), Piece->GetArrayField(TEXT("swaps_cm")));
			Pieces.Add(MakeShared<FJsonValueObject>(Addition));
			NewDetails[Index] = MakeShared<const TArray<FProcMeshSection>>(MoveTemp(Detail));
			Fit->Sections.Add(&Addition.Get(), NewDetails[Index]);
		}
		AcMineShoring::Append(Shoring.Find(Cells[Index]), Pieces);
		Record->SetArrayField(TEXT("pieces"), MoveTemp(Pieces));
		return Fit;
	});
	AcDungeonGeneration::FGeneratedBlock Result;
	TMap<const FJsonObject*, int32> Records;
	for (int32 Index = 0; Index < Cells.Num(); ++Index)
	{
		const TSharedPtr<FJsonObject>& Record = Fits[Index]->MemberRecords[0];
		int32* Known = Records.Find(Record.Get());
		if (!Known)
		{
			Known = &Records.Add(Record.Get(), Result.Records.Add(Record));
			for (const auto& Entry : Fits[Index]->Sections)
			{
				if (const FSectionsPtr Levels = Entry.Value.Pin())
				{
					Result.Sections.Add(Entry.Key, Levels);
				}
			}
		}
		Result.Cells.Add({Cells[Index], *Known, {}});
	}
	return Result;
}

IAcDungeonGenerationFamily::FJob FAcExcavatedPassage::MakeJob(
    const TSharedRef<const AcDungeonGeneration::FBlockSnapshot, ESPMode::ThreadSafe>& Block)
{
	if (!Block->Cells.ContainsByPredicate(
	        [](const TPair<uint32, FAcEnvCell>& Pair)
	        {
		        const int32 Count = Pair.Value.Portals.Num();
		        return AcVaultedChamber::IsCandidate(Pair.Value) || AcDarkChamber::IsCenter(Pair.Value) ||
		               AcDarkChamber::IsShaftHallCenter(Pair.Value) ||
		               AcDarkChamber::IsFlatRoomCandidate(Pair.Value) || AcDarkChamber::IsBankedRoomCandidate(Pair.Value) ||
		               AcDarkChamber::IsWidePassageCandidate(Pair.Value) || AcDarkChamber::IsBridgeDeck(Pair.Value) ||
		               AcChamberFit::IsSideChamberCenter(Pair.Value) ||
		               AcDarkChamber::IsGallerySeed(Pair.Value) || AcDarkChamber::IsLowEntrance(Pair.Value) || AcDarkChamber::IsMineSeed(Pair.Value) ||
		               (Count > 0 && Count <= 4 &&
		               (Pair.Value.Surfaces.Contains(0x080003B8u) || Pair.Value.Surfaces.Contains(0x08000247u)));
	        }))
	{
		return {};
	}
	return [Block, Cache = Session]() { return GeneratePassages(*Block, *Cache); };
}

void FAcExcavatedPassage::Dress(UAcDungeonGenerationService& Service, UStaticMeshComponent& Shell, const FAcEnvCell& Cell, uint32 FullCellId,
                                int32 Record, const TMap<FName, int32>& Slots, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	const FJsonObject* Spec = Service.FindRecord(Record);
	if (!Spec || Shell.ComponentHasTag(GetBindingTag(*Spec, Record)))
	{
		return;
	}
	if (Spec->GetBoolField(TEXT("authored_finish")) || !Spec->GetBoolField(TEXT("replace_source")))
	{
		Service.Request(Shell, Record);
		return;
	}
	const bool bWarm = Spec->GetBoolField(TEXT("warm"));
	TArray<TWeakObjectPtr<UTexture>> Textures = AcEarthTunnel::ReadBeds(Shell, Cell, Slots, bWarm);
	if (!Textures[0].IsValid() || !Textures[1].IsValid())
	{
		return;
	}
	for (auto It = SourceTextures.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid())
		{
			It.RemoveCurrent();
		}
	}
	SourceTextures.Add(&Shell, MoveTemp(Textures));
	Service.Request(Shell, Record);
}

void FAcExcavatedPassage::OnAttached(UStaticMeshComponent& Shell, const FJsonObject& Record, const TArray<UStaticMeshComponent*>& Pieces)
{
	if (Record.GetBoolField(TEXT("authored_finish")))
	{
		bool bDeepGallery = false;
		Record.TryGetBoolField(TEXT("deep_gallery"), bDeepGallery);
		bool bFlatRoom = false;
		Record.TryGetBoolField(TEXT("flat_room"), bFlatRoom);
		for (UStaticMeshComponent* Piece : Pieces)
		{
			if (bDeepGallery) { Piece->ComponentTags.AddUnique(TEXT("deep_gallery")); }
			if (bFlatRoom) { Piece->ComponentTags.AddUnique(TEXT("flat_room")); }
			if (Piece->ComponentHasTag(TEXT("chamber_roots")))
			{
				Piece->SetEvaluateWorldPositionOffset(false);
				Piece->UpdateInitialEvaluateWorldPositionOffset();
			}
		}
		return;
	}
	TArray<TWeakObjectPtr<UTexture>> Textures;
	if (!SourceTextures.RemoveAndCopyValue(&Shell, Textures))
	{
		return;
	}
	for (UStaticMeshComponent* Piece : Pieces)
	{
		if (Piece->ComponentHasTag(TEXT("earth_pillars"))) { UAcEarthPillarBinding::Installed(Shell); }
		if (UMaterialInstanceDynamic* Material = Piece->CreateDynamicMaterialInstance(0))
		{
			Material->SetTextureParameterValue(TEXT("LowerBed"), Textures[0].Get());
			Material->SetTextureParameterValue(TEXT("UpperBed"), Textures[1].Get());
			Material->SetScalarParameterValue(TEXT("Ochre"), Record.GetBoolField(TEXT("warm")) ? 1.f : 0.f);
			Material->SetScalarParameterValue(TEXT("MixedEnds"), Record.GetNumberField(TEXT("mixed_ends")));
		}
	}
}
