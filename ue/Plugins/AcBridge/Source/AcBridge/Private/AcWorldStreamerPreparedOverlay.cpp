#include "AcWorldStreamer.h"
#include "AcWorldStreamerState.h"

#include "AcAssetLibrary.h"
#include "AcCore/AcDatOverlay.h"
#include "AcCore/AcPhysicsDat.h"
#include "AcDatMesh.h"
#include "AcDatRoomSurface.h"
#include "AcDatStaticModel.h"
#include "AcRuntimeStaticMesh.h"
#include "Algo/AnyOf.h"
#if WITH_EDITOR
#include "AcVissidalTrial.h"
#endif
#include "Util/AcFrameMath.h"
#include "Util/AcTerrainMath.h"

// Prepared content beside records the server changed since (#10013): which models and which of the ground's openings
// still stand.

bool UAcWorldStreamer::IsChangedModel(uint32 ModelId)
{
	if (State().ChangedPortalRecords.IsEmpty())
	{
		return false;
	}
	if (const bool* bKnown = State().ChangedModels.Find(ModelId))
	{
		return *bKnown;
	}
	bool bChanged = State().ChangedPortalRecords.Contains(ModelId);
	const FString* Directory = FindWorldDatDirectory();
	if (!bChanged && (ModelId >> 24) == 2 && Directory && !Directory->IsEmpty())
	{
		std::vector<uint8> Bytes;
		AcCore::FDatSetup Setup;
		if (AcDatRoom::ReadPortalRecord(std::filesystem::path(*(*Directory / TEXT("client_portal.dat"))), ModelId, Bytes) &&
			AcCore::DecodeDatSetup(Bytes.data(), Bytes.size(), Setup))
		{
			for (const uint32 Part : Setup.Parts)
			{
				bChanged |= State().ChangedPortalRecords.Contains(Part);
			}
		}
	}
	return State().ChangedModels.Add(ModelId, bChanged);
}

UStaticMesh* UAcWorldStreamer::ResolvePlacedMesh(uint32 ModelId, bool* bOutPending)
{
	return ResolvePlacedMesh(ModelId, {}, bOutPending);
}

UStaticMesh* UAcWorldStreamer::ResolvePlacedMesh(
	uint32 ModelId, TOptional<uint32> PlacementVariant, bool* bOutPending)
{
	if (IsChangedModel(ModelId))
	{
		// Without a usable current model there is nothing to draw, as in retail; never its earlier shape.
		if (bOutPending)
		{
			*bOutPending = false;
		}
		const FAcDatMesh* Mesh = ResolveDatOutdoorMesh(ModelId);
		return Mesh ? Mesh->GetMesh() : nullptr;
	}
	UStaticMesh* Resolved = Assets->ResolveStreamedMesh(ModelId, PlacementVariant, bOutPending);
#if WITH_EDITOR
	// Keep the catalog, Original View, and native collision unchanged during the art trial.
	if (Resolved)
	{
		if (UStaticMesh* Trial = AcVissidalTrial::FindReplacement(ModelId, *Resolved))
		{
			return Trial;
		}
	}
#endif
	return Resolved;
}

void UAcWorldStreamer::RefreshChangedModels(const AcCore::FDatOverlayChanges& Changes)
{
	if (State().PreparedDatDirectory.IsEmpty())
	{
		return;
	}
	const TMap<uint32, bool> Earlier = MoveTemp(State().ChangedModels);
	const TSet<uint32> EarlierRecords = State().ChangedPortalRecords;
	State().ChangedModels.Reset();
	if (Changes.bReset)
	{
		FindChangedModels();
	}
	else
	{
		for (const uint32 Id : Changes.Ids)
		{
			if (State().PreparedOverlay.HasPortalRecordChanged(State().PreparedDatDirectory, Id))
			{
				State().ChangedPortalRecords.Add(Id);
			}
			else
			{
				State().ChangedPortalRecords.Remove(Id);
			}
		}
	}
	const auto IsScene = [](uint32 Id) { return (Id >> 24) == 0x12 || Id == 0x13000000u; };
	const bool bScenesChanged = Changes.bReset || Algo::AnyOf(Changes.Ids, IsScene);
	const auto IsRoomShape = [](uint32 Id) { return (Id >> 24) == 0x0D; };
	if (!Changes.bReset && Algo::AnyOf(Changes.Ids, IsRoomShape))
	{
		State().NewEnvironments = State().PreparedOverlay.FindNewEnvironments(State().PreparedDatDirectory);
	}
	if (bScenesChanged || Algo::AnyOf(EarlierRecords, IsRoomShape) || Algo::AnyOf(State().ChangedPortalRecords, IsRoomShape))
	{
		ResetDatOutdoors(); // the ground's openings are the rooms' floors, and what grows on it is the scenes'
	}
	const auto IsAffected = [this, &Earlier](const FAcScenePlacement& Placement)
	{
		return Earlier.FindRef(Placement.ModelId) || IsChangedModel(Placement.ModelId);
	};
	TSet<uint32> Built;
	State().SceneActors.GetKeys(Built);
	for (const TPair<uint32, FAcPendingSceneBuild>& Pending : State().PendingSceneBuilds)
	{
		Built.Add(Pending.Key);
	}
	for (const uint32 Word : Built)
	{
		const TArray<FAcScenePlacement>* Placements = ResolveScenePlacements(Word);
		if (Placements && Placements->ContainsByPredicate(IsAffected))
		{
			RetireDatOutdoorPlacements(Word);
		}
	}
	RetireSceneryOf([this, &Earlier](uint32 ModelId) { return Earlier.FindRef(ModelId) || IsChangedModel(ModelId); });
	State().EnvCellActors.GetKeys(Built);
	for (const TPair<uint32, FAcPendingEnvCellBuild>& Pending : State().PendingEnvCellBuilds)
	{
		Built.Add(Pending.Key);
	}
	for (const uint32 Id : Built)
	{
		// The room itself, its own objects, and the landblock's objects that stand in it.
		const FAcEnvCell* Cell = State().EnvCellsByCell.Find(Id);
		const uint32 Shape = Cell ? 0x0D000000u | (Cell->ShapeKey >> 16) : 0;
		const TArray<FAcScenePlacement>* Contained = State().EnvCellContainedStatics.Find(Id);
		const FAcPendingEnvCellBuild* Pending = State().PendingEnvCellBuilds.Find(Id);
		if (EarlierRecords.Contains(Shape) || State().ChangedPortalRecords.Contains(Shape) ||
			(Cell && Cell->Statics.ContainsByPredicate(IsAffected)) ||
			(Contained && Contained->ContainsByPredicate(IsAffected)) ||
			(Pending && Pending->ContainedStatics.ContainsByPredicate(IsAffected)))
		{
			RetireWorldDatEnvCellPresentation(Id);
		}
	}
}

/** One of the landblock's rooms is built from an Environment that changed, and its floor may be an opening in the ground. */
bool UAcWorldStreamer::HasChangedRoomShape(uint32 Word) const
{
	TArray<TPair<uint16, FAcEnvCell>> Rooms;
	uint32 Declared = 0;
	return Algo::AnyOf(State().ChangedPortalRecords, [](uint32 Id) { return (Id >> 24) == 0x0D; }) &&
		ReadEnvCellBlock(Word, Rooms, Declared) && Rooms.ContainsByPredicate([this](const TPair<uint16, FAcEnvCell>& Room)
			{ return State().ChangedPortalRecords.Contains(0x0D000000u | (Room.Value.ShapeKey >> 16)); });
}

bool UAcWorldStreamer::UsesPreparedOpenings(uint32 Word) const
{
	const FAcDatOutdoorBlock* Block = State().DatOutdoorBlocks.Find(Word);
	return !Block || Block->bKeepsOpenings;
}

static bool IsBuilding(const FAcScenePlacement& Placement)
{
	return (Placement.PlacementId >> 30) == 0;
}

bool FAcDatOutdoorBlock::IsSameObject(const FAcScenePlacement& One, const FAcScenePlacement& Other)
{
	return One.ModelId == Other.ModelId && IsBuilding(One) == IsBuilding(Other) &&
		One.AcPos.Equals(Other.AcPos, 0.01) && One.AcRot.Equals(Other.AcRot, 0.001);
}

void FAcDatOutdoorBlock::KeepStandingPlacements(TConstArrayView<FAcScenePlacement> Prepared)
{
	constexpr uint32 KindMask = 0xC0000000u;
	constexpr uint32 NewPlacement = 0x20000000u; // the prepared ids count up from 1
	for (FAcScenePlacement& Placement : Placements)
	{
		const FAcScenePlacement* Same = Prepared.FindByPredicate([&](const FAcScenePlacement& Earlier)
		{
			return Earlier.PlacementId && IsSameObject(Earlier, Placement) && !StandingPlacements.Contains(Earlier.PlacementId);
		});
		if (Same)
		{
			Placement = *Same;
			StandingPlacements.Add(Placement.PlacementId);
		}
		else
		{
			Placement.PlacementId = (Placement.PlacementId & KindMask) | NewPlacement | (Placement.PlacementId & ~KindMask);
		}
	}
}

bool UAcWorldStreamer::IsPlacedFromDats(uint32 Word, const FAcScenePlacement& Placement) const
{
	const FAcDatOutdoorBlock* Block = State().DatOutdoorBlocks.Find(Word);
	return Block && !Block->StandingPlacements.Contains(Placement.PlacementId);
}

static bool FindReach(const std::filesystem::path& Portal, const FAcScenePlacement& Building, FBox2D& OutReach)
{
	FAcRuntimeStaticMeshData Geometry;
	if (!AcDatStaticModel::ReadGeometry(Portal, Building.ModelId, Geometry))
	{
		return false;
	}
	const FQuat Rotation(Building.AcRot.X, -Building.AcRot.Y, Building.AcRot.Z, -Building.AcRot.W);
	OutReach = FBox2D(ForceInit);
	for (const FAcRuntimeStaticMeshVertex& Vertex : Geometry.Vertices)
	{
		const FVector Placed = Rotation.RotateVector(FVector(Vertex.Position)) / AcUtil::AcToUe;
		OutReach += FVector2D(Building.AcPos.X + Placed.X, Building.AcPos.Y - Placed.Y);
	}
	return static_cast<bool>(OutReach.bIsValid);
}

void UAcWorldStreamer::FindLostOpenings(uint32 Word, FAcDatOutdoorBlock& Block)
{
	TMap<uint32, TArray<FAcScenePlacement>> Scratch;
	const TArray<FAcScenePlacement>* Prepared = State().LandblockScenePlacements.Find(Word);
	if (!Prepared)
	{
		Prepared = ResolvePlacementBlock(Word, State().SceneObjectsBin, Scratch);
	}
	const FString* Directory = FindWorldDatDirectory();
	Block.KeepStandingPlacements(Prepared ? *Prepared : TArray<FAcScenePlacement>());
	if (!Directory || Directory->IsEmpty())
	{
		return;
	}
	const std::filesystem::path Portal(*(*Directory / TEXT("client_portal.dat")));
	TArray<TPair<uint16, FAcEnvCell>> Rooms;
	uint32 Declared = 0;
	if (!Prepared || !ReadEnvCellBlock(Word, Rooms, Declared))
	{
		return;
	}
	TArray<const FAcEnvCell*> ChangedRooms;
	for (const TPair<uint16, FAcEnvCell>& Room : Rooms)
	{
		const uint32 Id = (Word << 16) | Room.Key;
		std::vector<uint8> Bytes;
		const bool bRoomChanged = State().PreparedOverlay.IsCellRecordListed(Id) ? !State().PreparedOverlay.IsCellRecordPrepared(Id) :
			AcCore::ReadDatOverlayRecord(AcCore::EDatOverlayFile::Cell, Id, Bytes, 0) != AcCore::EDatOverlayRecord::Absent;
		// The openings are the rooms' own floors, so a changed room shape moves them as well.
		if (bRoomChanged || State().ChangedPortalRecords.Contains(0x0D000000u | (Room.Value.ShapeKey >> 16)))
		{
			ChangedRooms.Add(&Room.Value);
		}
	}
	TArray<FBox2D> Lost;
	for (const FAcScenePlacement& Building : *Prepared)
	{
		if (!IsBuilding(Building))
		{
			continue;
		}
		// A building's rooms share its frame.
		const int32 RoomsChanged = ChangedRooms.RemoveAll([&Building](const FAcEnvCell* Room)
			{ return Room->AcPos.Equals(Building.AcPos, 0.01); });
		if (Block.StandingPlacements.Contains(Building.PlacementId) && !RoomsChanged)
		{
			continue;
		}
		FBox2D Reach;
		if (!FindReach(Portal, Building, Reach))
		{
			return;
		}
		Lost.Add(Reach);
	}
	// A changed room of no known building could have opened the ground anywhere.
	if (ChangedRooms.IsEmpty())
	{
		Block.bKeepsOpenings = true;
		Block.LostOpenings = MoveTemp(Lost);
	}
}

void UAcWorldStreamer::FillLostOpenings(const FAcDatOutdoorBlock& Block, uint32 Word, TArray<float>& InOutCut) const
{
	constexpr int32 Side = 8;
	constexpr float Cell = AcUtil::AcLandblockMeters / Side;
	bool bFill[Side][Side] = {};
	for (const FBox2D& Lost : Block.LostOpenings)
	{
		for (int32 X = FMath::Max(0, FMath::FloorToInt32(Lost.Min.X / Cell)); X < FMath::Min<int32>(Side, FMath::CeilToInt32(Lost.Max.X / Cell)); ++X)
		{
			for (int32 Y = FMath::Max(0, FMath::FloorToInt32(Lost.Min.Y / Cell)); Y < FMath::Min<int32>(Side, FMath::CeilToInt32(Lost.Max.Y / Cell)); ++Y)
			{
				bFill[X][Y] = true;
			}
		}
	}
	// Triangles of (x, y) corners, each inside one ground cell: a cell with a lost opening gets its two whole ones back.
	TArray<float> Cut;
	Cut.Reserve(InOutCut.Num());
	for (int32 Index = 0; Index + 5 < InOutCut.Num(); Index += 6)
	{
		const float* At = &InOutCut[Index];
		const int32 X = FMath::Clamp(static_cast<int32>((At[0] + At[2] + At[4]) / (3.0f * Cell)), 0, Side - 1);
		const int32 Y = FMath::Clamp(static_cast<int32>((At[1] + At[3] + At[5]) / (3.0f * Cell)), 0, Side - 1);
		if (!bFill[X][Y])
		{
			Cut.Append(At, 6);
		}
	}
	for (int32 X = 0; X < Side; ++X)
	{
		for (int32 Y = 0; Y < Side; ++Y)
		{
			if (!bFill[X][Y])
			{
				continue;
			}
			int32 Corners[6];
			AcTerrainMath::AcCellTriangles(AcTerrainMath::AcSplitDir((Word >> 8) & 0xFF, Word & 0xFF, X, Y), 0, 1, 2, 3, Corners);
			for (const int32 Corner : Corners)
			{
				Cut.Add((X + (Corner & 1)) * Cell);
				Cut.Add((Y + (Corner >> 1)) * Cell);
			}
		}
	}
	InOutCut = MoveTemp(Cut);
}
