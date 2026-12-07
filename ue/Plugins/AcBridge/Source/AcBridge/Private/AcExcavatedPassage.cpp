#include "AcExcavatedPassage.h"

#include "AcDungeonGenerationService.h"
#include "AcEnvCellProfile.h"
#include "AcExcavatedPassageMesh.h"
#include "Components/StaticMeshComponent.h"
#include "Dom/JsonValue.h"
#include "Engine/Texture.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "ProceduralMeshComponent.h"

namespace
{
enum class EPart : uint8
{
	None,
	Center,
	PositiveX,
	NegativeX,
	PositiveY,
	Bend,
	Connector,
	Descent,
	GrayStraight,
	GrayElbow,
	ElbowNorthMouth,
	ElbowToConnector,
	Landing,
	LandingNorth,
	LandingEntry,
	LandingSouth,
	LandingFar,
	ChamberEntry,
	ChamberThroat,
	ChamberBank,
	ChamberFloor,
	ChamberExit,
	ChamberExitThroat,
	ChamberCorner,
	ChamberCapCorner,
	ChamberCapEdge,
	ChamberCapEntry,
	ChamberCapCenter,
	ChamberBody
};
struct FPassageProfile
{
	EPart Part = EPart::None;
	FBox Bounds{ForceInit};
	TArray<AcEnvCellProfile::FFace> Faces;
	TArray<FBox> Openings;
};
} // namespace

static const FPassageProfile PassageProfiles[] = {
#include "AcExcavatedPassageProfiles.inl"
};

static const FPassageProfile ChamberProfiles[] = {
#include "AcExcavatedChamberProfiles.inl"
};

static EPart IdentifyPassage(const FAcEnvCell& Cell)
{
	if (!Cell.Surfaces.Contains(0x080003B8u) && !Cell.Surfaces.Contains(0x08000247u))
	{
		return EPart::None;
	}
	for (const FPassageProfile& Profile : PassageProfiles)
	{
		// A straight can link to two chamber cells through the same physical opening.
		// Matches checks every portal's bounds and requires both ends to be present.
		if ((Profile.Part == EPart::GrayStraight || Cell.Portals.Num() == Profile.Openings.Num()) &&
			AcEnvCellProfile::Matches(Cell, Profile.Faces, Profile.Bounds, Profile.Openings))
		{
			return Profile.Part;
		}
	}
	return EPart::None;
}

static bool Reciprocal(const FAcEnvCell& Other, uint32 Id, const FAcEnvCellPortal& Portal, const FAcEnvCell& Cell)
{
	const FVector Center = Cell.AcPos + Cell.AcRot.RotateVector((Portal.Min + Portal.Max) * .5);
	return Other.Portals.ContainsByPredicate([&](const FAcEnvCellPortal& Back) {
		return Back.OtherCell == (Id & 0xffff) && Back.bHasBounds &&
		       Center.Equals(Other.AcPos + Other.AcRot.RotateVector((Back.Min + Back.Max) * .5), .02);
	});
}

// The short connector runs along local +X, the descending passage along +Y.
static FTransform PassageToBay(EPart Mouth, EPart Part)
{
	const double Yaw = Mouth == EPart::PositiveY ? 90. : (Mouth == EPart::NegativeX ? 180. : 0.);
	const FQuat Turn = FRotator(0., Yaw, 0.).Quaternion();
	const FQuat Rotation = Part == EPart::Descent ? FRotator(0., Yaw - 90., 0.).Quaternion() : Turn;
	return FTransform(Rotation, Turn.RotateVector(FVector(1000., 0., 0.)));
}

static bool FitsConnectorFrame(const FAcEnvCell& Bay, const FTransform& Frame, const FAcEnvCell& Connector)
{
	const FVector ToAc(1., -1., 1.);
	const FVector Offset = Bay.AcRot.UnrotateVector(Connector.AcPos - Bay.AcPos);
	const FQuat Turn = Bay.AcRot.Inverse() * Connector.AcRot;
	return Offset.Equals(Frame.GetTranslation() * ToAc / 100., .005) &&
		Turn.RotateVector(FVector::XAxisVector).Equals(Frame.TransformVectorNoScale(FVector::XAxisVector) * ToAc, .0005) &&
		Turn.RotateVector(FVector::UpVector).Equals(FVector::UpVector, .0005);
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
			!Reciprocal(Mouth, CenterId, Portal, Center)) { return; }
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

static FTransform ChamberFrame(int32 Key)
{
	const int32 Tile = Key / 4;
	return FTransform(FRotator(0., (Key % 4) * 90., 0.),
		FVector((Tile % 3) * 1000., ((Tile / 3) % 3) * 1000., (Tile / 9) * 600.));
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
	if (!FitsConnectorFrame(Entry, ChamberFrame(OutKey), Cell)) { return false; }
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
			if (Neighbor && !Visited.Contains(Other) && Reciprocal(*Neighbor, Id, Portal, Cell)) { Pending.Add(Other); }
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
			if (Cell && FitsConnectorFrame(Entry, Frame, *Cell) && Reciprocal(*Cell, From, Portal, Source) &&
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

// Both sides of a measured, reciprocal exit use one signed chart.
static TMap<uint32, FTransform> FitChamberMouths(const AcDungeonGeneration::FBlockSnapshot& Block,
	const TMap<uint32, EPart>& Accepted, const TMap<uint32, int32>& Frames, const TMap<uint32, uint32>& Owners)
{
	TMap<uint32, FTransform> Mouths;
	TSet<uint32> JoinedChambers;
	const FTransform MouthFrame = AcExcavatedPassageMesh::ChamberMouthFrame();
	for (const TPair<uint32, int32>& Member : Frames)
	{
		if (Member.Value / 4 != 5)
		{
			continue;
		}
		const FAcEnvCell& Wall = *Block.Find(Member.Key);
		const FAcEnvCell& Entry = *Block.Find(Owners.FindChecked(Member.Key));
		for (const FAcEnvCellPortal& Portal : Wall.Portals)
		{
			const uint32 OtherId = (Member.Key & 0xffff0000u) | Portal.OtherCell;
			if (!Portal.bHasBounds || Accepted.FindRef(OtherId) != EPart::GrayStraight)
			{
				continue;
			}
			const FAcEnvCell& Other = *Block.Find(OtherId);
			const FVector Center = ChamberFrame(Member.Value).TransformPosition((Portal.Min + Portal.Max) * FVector(50., -50., 50.));
			if (FMath::Abs(Center.X - 2500.) > 2. || FMath::Abs(Center.Y - 1000.) > 2. ||
				!Reciprocal(Other, Member.Key, Portal, Wall))
			{
				continue;
			}
			const FVector Delta = Entry.AcRot.UnrotateVector(Other.AcPos - Entry.AcPos) * FVector(100., -100., 100.);
			const FVector Axis = Entry.AcRot.UnrotateVector(Other.AcRot.RotateVector(FVector::XAxisVector));
			const double Yaw = FMath::RoundToInt(FMath::Atan2(-Axis.Y, Axis.X) / UE_HALF_PI) * 90.;
			const FTransform OtherFrame(FRotator(0., Yaw, 0.), Delta.GridSnap(.05));
			if (FitsConnectorFrame(Entry, OtherFrame, Other))
			{
				Mouths.Add(OtherId, OtherFrame * MouthFrame);
				JoinedChambers.Add(Owners.FindChecked(Member.Key));
			}
		}
	}
	for (const TPair<uint32, int32>& Member : Frames)
	{
		if (JoinedChambers.Contains(Owners.FindChecked(Member.Key)))
		{
			Mouths.Add(Member.Key, ChamberFrame(Member.Value) * MouthFrame);
		}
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
			!Reciprocal(Mouth, CenterId, Portal, Center)) { return; }
		if (Part == EPart::LandingEntry) { EntryId = Id; }
		Seen.Add(Part);
		Members.Add(Id, Part);
	}
	if (Seen.Num() != 4) { return; }
	Members.Add(CenterId, EPart::Landing);
	Accepted.Append(Members);

	const FAcEnvCell& Entry = *Block.Find(EntryId);
	const FTransform ToLanding(FRotator(0., -90., 0.), FVector(0., 1000., -600.));
	for (const FAcEnvCellPortal& Door : Entry.Portals)
	{
		const uint32 RampId = BlockId | Door.OtherCell;
		if (Accepted.FindRef(RampId) != EPart::Descent) { continue; }
		const FAcEnvCell& Ramp = *Block.Find(RampId);
		if (FitsConnectorFrame(Ramp, ToLanding, Entry) && Reciprocal(Ramp, EntryId, Door, Entry))
		{
			JoinedSockets.Add(RampId);
			for (const TPair<uint32, EPart>& Member : Members) { JoinedSockets.Add(Member.Key); }
			return;
		}
	}
}

static AcDungeonGeneration::FGeneratedBlock GeneratePassages(const AcDungeonGeneration::FBlockSnapshot& Block,
                                                             AcDungeonRecipeGenerator::FSession& Session)
{
	using namespace AcDungeonRecipeGenerator;
	TMap<uint32, EPart> Candidates, Accepted;
	TMap<uint32, int32> ChamberFrames;
	TMap<uint32, uint32> ChamberOwners;
	TMap<uint32, EPart> Extensions;
	TSet<uint32> JoinedSockets;
	for (const TPair<uint32, FAcEnvCell>& Pair : Block.Cells)
	{
		const FPassageProfile& Entry = ChamberProfiles[0];
		if (Pair.Value.Surfaces.Contains(0x080003B8u) && Pair.Value.Surfaces.Contains(0x0800017Bu) &&
			AcEnvCellProfile::Matches(Pair.Value, Entry.Faces, Entry.Bounds, Entry.Openings))
		{
			FitChamberApproach(Block, Pair.Key, Accepted, ChamberFrames, ChamberOwners);
		}
		const EPart Kind = IdentifyPassage(Pair.Value);
		if (Kind != EPart::None)
		{
			Candidates.Add(Pair.Key, Kind);
		}
	}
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
			    !Pair.Value.AcRot.Equals(Other->AcRot, .001) || !Reciprocal(*Other, Pair.Key, Portal, Pair.Value))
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
				if (Candidates.FindRef(OtherId) == EPart::Bend && Reciprocal(*Block.Find(OtherId), Id, Portal, Mouth))
				{
					Accepted.Add(OtherId, EPart::Bend);
				}
				const EPart Exit = Candidates.FindRef(OtherId);
				if (Exit == EPart::Connector || Exit == EPart::Descent)
				{
					const FAcEnvCell& Connector = *Block.Find(OtherId);
					const EPart Direction = Candidates.FindChecked(Id);
					if (FitsConnectorFrame(Mouth, PassageToBay(Direction, Exit), Connector) && Reciprocal(Connector, Id, Portal, Mouth))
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
		if (Candidate.Value == EPart::GrayStraight) { Accepted.Add(Candidate.Key, Candidate.Value); }
		else if (Candidate.Value == EPart::Landing) { FitFourWay(Block, Candidates, Candidate.Key, Accepted, JoinedSockets); }
		else if (Candidate.Value == EPart::GrayElbow) { FitGrayElbow(Block, Candidates, Candidate.Key, Accepted); }
	}
	const TMap<uint32, FTransform> Mouths = FitChamberMouths(Block, Accepted, ChamberFrames, ChamberOwners);
	TMap<uint32, TArray<AcExcavatedPassageMesh::FRoofTile>> Roofs;
	for (const TPair<uint32, int32>& Member : ChamberFrames)
	{
		const FTransform Frame = ChamberFrame(Member.Value);
		if (Frame.GetTranslation().Z > 0.)
		{
			Roofs.FindOrAdd(ChamberOwners.FindChecked(Member.Key)).Add({Block.Find(Member.Key), Frame});
		}
	}
	TArray<uint32> Cells;
	Accepted.GetKeys(Cells);
	Cells.Sort();
	TArray<FSHAHash> Keys;
	for (const uint32 Id : Cells)
	{
		const FAcEnvCell& Cell = *Block.Find(Id);
		AcDungeonGeneration::FKeyWriter Writer;
		Writer.Word(Cell.ShapeKey);
		Writer.Word(static_cast<uint32>(Accepted[Id]));
		Writer.Word(static_cast<uint32>(Extensions.FindRef(Id)));
		Writer.Word(JoinedSockets.Contains(Id) ? 1u : 0u);
		if (const int32* Key = ChamberFrames.Find(Id)) { Writer.Word(*Key); }
		const FTransform* Mouth = Mouths.Find(Id);
		Writer.Word(Mouth ? 1u : 0u);
		if (Mouth)
		{
			const FVector Origin = Mouth->GetTranslation();
			Writer.Word(static_cast<uint32>(FMath::RoundToInt(Origin.X * 20.)));
			Writer.Word(static_cast<uint32>(FMath::RoundToInt(Origin.Y * 20.)));
			Writer.Word(static_cast<uint32>(FMath::RoundToInt(Origin.Z * 20.)));
			Writer.Word(static_cast<uint32>(FMath::RoundToInt(Mouth->Rotator().Yaw)));
		}
		for (const uint32 Finish : Cell.Surfaces)
		{
			Writer.Word(Finish);
		}
		Keys.Add(Writer.Finish());
	}
	TArray<FSectionsPtr> NewLevels, NewRoots;
	NewLevels.SetNum(Cells.Num());
	NewRoots.SetNum(Cells.Num());
	const auto Fits = AcDungeonGeneration::FitDistinct(Session, Keys, [&](int32 Index) {
		const EPart Part = Accepted.FindChecked(Cells[Index]);
		using AcExcavatedPassageMesh::ELowerFit;
		const bool bJoined = JoinedSockets.Contains(Cells[Index]);
		const bool bBend = Part == EPart::Bend;
		const bool bDescent = Part == EPart::Descent;
		const bool bConnector = Part == EPart::Connector || bDescent;
		ELowerFit LowerFit = ELowerFit::None;
		const TCHAR* Name = TEXT("gray_junction");
		const bool bChamber = Part == EPart::ChamberBody;
		const bool bApron = Part >= EPart::ChamberEntry && !bChamber;
		if (bChamber) { Name = TEXT("excavated_chamber"); }
		else if (bApron) { Name = TEXT("chamber_approach"); }
		else if (Part >= EPart::Landing)
		{
			LowerFit = bJoined ? ELowerFit::Landing : ELowerFit::Crossing;
			Name = bJoined ? TEXT("gray_landing") : TEXT("gray_crossing");
		}
		else if (Part == EPart::GrayElbow || Part == EPart::ElbowToConnector)
		{
			LowerFit = Part == EPart::GrayElbow ? ELowerFit::Elbow : ELowerFit::ElbowToConnector;
			Name = TEXT("gray_elbow");
		}
		else if (Part == EPart::GrayStraight)
		{
			LowerFit = ELowerFit::Straight;
			Name = TEXT("gray_straight");
		}
		else if (bDescent)
		{
			LowerFit = bJoined ? ELowerFit::Ramp : ELowerFit::None;
			Name = TEXT("gray_descent");
		}
		else if (bBend) { Name = TEXT("warm_passage"); }
		else if (bConnector) { Name = TEXT("gray_connector"); }
		const EPart Direction = Extensions.FindRef(Cells[Index]);
		const FTransform Frame = bConnector ? PassageToBay(Direction, Part) : FTransform::Identity;
		const TSharedRef<FJsonObject> Piece = MakeShared<FJsonObject>();
		Piece->SetStringField(TEXT("name"), Name);
		Piece->SetStringField(TEXT("material"), bChamber ? TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/EarthTunnel/CutEarth/M_ChamberEarth") :
			bApron ? TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/EarthTunnel/M_MossTransition") :
			TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/EarthTunnel/Junction/M_ExcavatedPassage"));
		Piece->SetBoolField(TEXT("untraced"), bApron);
		Piece->SetBoolField(TEXT("architecture"), !bApron);
		Piece->SetBoolField(TEXT("retain_source"), true);
		Piece->SetArrayField(TEXT("swaps_cm"), {MakeShared<FJsonValueNumber>(1800.), MakeShared<FJsonValueNumber>(3600.)});
		const TSharedRef<FJsonObject> Record = MakeShared<FJsonObject>();
		TArray<TSharedPtr<FJsonValue>> Pieces{MakeShared<FJsonValueObject>(Piece)};
		Record->SetBoolField(TEXT("replace_source"), !bApron);
		Record->SetBoolField(TEXT("warm"), bBend);
		Record->SetBoolField(TEXT("authored_finish"), bChamber);
		const FTransform ApproachFrame = Part == EPart::ChamberBank ? FTransform(FVector(0., 1000., 0.)) :
			Part == EPart::ChamberFloor ? FTransform(FRotator(0., -90., 0.), FVector(1000., 1000., 0.)) : FTransform::Identity;
		const FAcEnvCell& Cell = *Block.Find(Cells[Index]);
		TArray<FProcMeshSection> Levels = bChamber ?
			AcExcavatedPassageMesh::BuildChamber(Cell, ChamberFrame(ChamberFrames.FindChecked(Cells[Index]))) : bApron ?
			AcExcavatedPassageMesh::BuildApproach(Cell, ApproachFrame) :
			AcExcavatedPassageMesh::Build(Cell, bBend, Direction != EPart::None ? &Frame : nullptr, bDescent, LowerFit);
		if (const FTransform* Mouth = Mouths.Find(Cells[Index]))
		{
			AcExcavatedPassageMesh::ApplyMouthChart(Levels, *Mouth);
		}
		NewLevels[Index] = MakeShared<const TArray<FProcMeshSection>>(MoveTemp(Levels));
		const TSharedRef<FPlacementFit> Fit = MakeShared<FPlacementFit>();
		Fit->MemberRecords.Add(Record);
		Fit->Sections.Add(&Piece.Get(), NewLevels[Index]);
		if (bChamber)
		{
			const uint32 Id = Cells[Index];
			const FTransform RoomFrame = ChamberFrame(ChamberFrames.FindChecked(Id));
			if (RoomFrame.GetTranslation().Z > 0.)
			{
				const auto& Roof = Roofs.FindChecked(ChamberOwners.FindChecked(Id));
				TArray<FProcMeshSection> Roots = AcExcavatedPassageMesh::BuildChamberRoots(Roof, RoomFrame);
				if (Roots.Num() > 0 && !Roots[0].ProcIndexBuffer.IsEmpty())
				{
					for (int32 Level = 1; Level < Roots.Num(); ++Level)
					{
						if (Roots[Level].ProcIndexBuffer.IsEmpty())
						{
							Roots[Level] = Roots[Level - 1];
						}
					}
					const TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
					Root->SetStringField(TEXT("name"), TEXT("chamber_roots"));
					Root->SetStringField(TEXT("material"),
						TEXT("/Game/Mattekar/Rendition/WorldArt/TemperateCorner/M_BentEvergreenBark"));
					Root->SetBoolField(TEXT("untraced"), true);
					Root->SetArrayField(TEXT("swaps_cm"), {MakeShared<FJsonValueNumber>(1800.), MakeShared<FJsonValueNumber>(3600.)});
					Pieces.Add(MakeShared<FJsonValueObject>(Root));
					NewRoots[Index] = MakeShared<const TArray<FProcMeshSection>>(MoveTemp(Roots));
					Fit->Sections.Add(&Root.Get(), NewRoots[Index]);
				}
			}
		}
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
	        [](const TPair<uint32, FAcEnvCell>& Pair) { return (Pair.Value.Portals.Num() >= 2 && Pair.Value.Portals.Num() <= 4) && Pair.Value.Surfaces.Contains(0x080003B8u); }))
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
	const uint32 Low = bWarm ? 0x08000248u : 0x080003B9u, High = bWarm ? 0x08000247u : 0x080003B8u;
	TArray<TWeakObjectPtr<UTexture>> Textures;
	Textures.SetNum(2);
	for (const TPair<FName, int32>& Slot : Slots)
	{
		if (!Cell.Surfaces.IsValidIndex(Slot.Value))
		{
			continue;
		}
		const uint32 Surface = Cell.Surfaces[Slot.Value];
		if (Surface != Low && Surface != High)
		{
			continue;
		}
		const int32 MaterialIndex = Shell.GetMaterialIndex(Slot.Key);
		UMaterialInterface* Material = MaterialIndex != INDEX_NONE ? Shell.GetMaterial(MaterialIndex) : nullptr;
		UTexture* Texture = nullptr;
		if (Material && Material->GetTextureParameterValue(FMaterialParameterInfo(TEXT("BaseColor")), Texture))
		{
			Textures[Surface == High ? 1 : 0] = Texture;
		}
	}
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
		for (UStaticMeshComponent* Piece : Pieces)
		{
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
		if (UMaterialInstanceDynamic* Material = Piece->CreateDynamicMaterialInstance(0))
		{
			Material->SetTextureParameterValue(TEXT("LowerBed"), Textures[0].Get());
			Material->SetTextureParameterValue(TEXT("UpperBed"), Textures[1].Get());
		}
	}
}
