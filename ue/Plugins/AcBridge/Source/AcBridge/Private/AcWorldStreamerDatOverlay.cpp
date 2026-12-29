#include "AcEnvCellBlock.h"
#include "AcWorldStreamer.h"
#include "AcWorldStreamerState.h"

#include "AcCore/AcDatContainer.h"
#include "AcCore/AcDatOverlay.h"
#include "AcCore/AcPhysicsDat.h"
#include "AcAssetLibrary.h"
#include "AcBridgeReader.h"
#include "AcBridgeSubsystem.h"
#include "AcDatMesh.h"
#include "AcDatRoomGeometry.h"
#include "AcDatRoomSurface.h"
#include "AcRuntimeContentArchive.h"
#include "AcRuntimeStaticMesh.h"
#include "GameFramework/Actor.h"
#include <algorithm>

static bool IsEnvCellRecord(uint32 Id)
{
	const uint32 Index = Id & 0xFFFFu;
	return Index >= 0x100u && Index < 0xFFFEu;
}

static bool DecodeStreamedEnvCell(uint32 Id, const std::vector<uint8>& Bytes, FAcEnvCell& Out)
{
	AcCore::FDatEnvCell Cell;
	if (!AcCore::DecodeDatEnvCell(Bytes.data(), Bytes.size(), Cell) || Cell.Id != Id)
	{
		return false;
	}
	Out = {};
	Out.ShapeKey = ((Cell.EnvironmentId & 0xFFFFu) << 16) | Cell.CellStructure;
	Out.bSeenOutsideKnown = true;
	Out.bSeenOutside = (Cell.Flags & 1u) != 0;
	const AcCore::FDatFrame& Frame = Cell.Position;
	Out.AcPos = FVector(Frame.Origin.X, Frame.Origin.Y, Frame.Origin.Z);
	Out.AcRot = FQuat(Frame.X, Frame.Y, Frame.Z, Frame.W);
	for (uint32 Surface : Cell.Surfaces)
	{
		Out.Surfaces.Add(Surface);
	}
	for (uint16 Visible : Cell.VisibleCells)
	{
		Out.Visible.Add(Visible);
	}
	for (const AcCore::FDatCellPortal& Portal : Cell.Portals)
	{
		FAcEnvCellPortal& Opening = Out.Portals.AddDefaulted_GetRef();
		Opening.OtherCell = Portal.OtherCellId;
		Opening.PolygonId = Portal.PolygonId;
	}
	for (const AcCore::FDatStaticObject& Object : Cell.StaticObjects)
	{
		const AcCore::FDatFrame& Placement = Object.Position;
		Out.Statics.Add({0, Object.Id, FVector(Placement.Origin.X, Placement.Origin.Y, Placement.Origin.Z),
			FQuat(Placement.X, Placement.Y, Placement.Z, Placement.W), 1.0f});
	}
	return true;
}

void UAcWorldStreamer::SetWorldDatEnvCell(uint32 Id, TOptional<FAcEnvCell> Cell)
{
	State().DatRooms.Remove(Id);
	const uint32 Block = Id >> 16;
	const uint16 Index = static_cast<uint16>(Id);
	ForgetRoomsSeenFromOutside(Block);
	if (TArray<uint16>* Buildings = State().BuildingCellsByBlock.Find(Block))
	{
		Buildings->Remove(Index);
		if (Buildings->IsEmpty())
		{
			State().BuildingCellsByBlock.Remove(Block);
		}
	}
	if (Cell.IsSet())
	{
		if (Cell->bSeenOutside)
		{
			State().BuildingCellsByBlock.FindOrAdd(Block).Add(Index);
		}
		State().EnvCellsByCell.Add(Id, MoveTemp(Cell.GetValue()));
	}
	else
	{
		State().EnvCellsByCell.Remove(Id);
	}
	RetireWorldDatEnvCellPresentation(Id);
}

void UAcWorldStreamer::RetireWorldDatEnvCellPresentation(uint32 Id)
{
	CancelPendingEnvCell(Id);
	TArray<TWeakObjectPtr<AActor>> Actors;
	if (State().EnvCellActors.RemoveAndCopyValue(Id, Actors))
	{
		for (TWeakObjectPtr<AActor>& Weak : Actors)
		{
			State().ShellSpawnTransforms.Remove(Weak);
			if (AActor* Actor = Weak.Get())
			{
				RetireActor(*Actor);
			}
		}
	}
	State().EnvCellSetupMeshGenerations.Remove(Id);
	State().EnvCellContextualMeshGenerations.Remove(Id);
	State().EnvCellContainedStatics.Remove(Id);
	State().EnvCellRoomOverlap.Forget(Id); // the record changed: its room is measured again when it builds
	State().StreamSteadyKey = {};
}

bool UAcWorldStreamer::ReadServerRoom(uint32 Id, TOptional<FAcEnvCell>& OutRoom) const
{
	OutRoom.Reset();
	std::vector<uint8> Bytes;
	const AcCore::EDatOverlayRecord Record = AcCore::ReadWorldDatOverlayRecord(Id, Bytes);
	if (Record == AcCore::EDatOverlayRecord::Purged)
	{
		return true;
	}
	if (Record == AcCore::EDatOverlayRecord::Absent)
	{
		// The export's room came from a record the server took back since: the installed DAT's stands again, if it has one.
		if (!State().PreparedOverlay.IsCellRecordListed(Id))
		{
			return false;
		}
		const FString* Directory = FindWorldDatDirectory();
		if (!Directory || Directory->IsEmpty() || !AcCore::FDatContainer::ReadInstalledRecord(
			std::filesystem::path(*(*Directory / TEXT("client_cell_1.dat"))), Id, Bytes, 4 * 1024 * 1024))
		{
			return true;
		}
	}
	FAcEnvCell Decoded;
	if (Record == AcCore::EDatOverlayRecord::Invalid || !DecodeStreamedEnvCell(Id, Bytes, Decoded))
	{
		return false;
	}
	// The export's shape tables (portal planes, floor patches, arches) key on the shape, so a
	// patched cell that keeps an exported shape draws and collides like the exported one.
	State().EnvCellPortals->FillStreamedCellShape(Decoded);
	OutRoom.Emplace(MoveTemp(Decoded));
	return true;
}

void UAcWorldStreamer::ApplyWorldDatEnvCell(uint32 Id)
{
	// A room prepared from this very record is already loaded, with its dressing. One that was overridden
	// meanwhile keeps following the overlay.
	if (!IsEnvCellRecord(Id) ||
		(!State().OverriddenEnvCells.Contains(Id) && State().PreparedOverlay.IsCellRecordPrepared(Id)))
	{
		return;
	}
	TOptional<FAcEnvCell> NewCell;
	if (!ReadServerRoom(Id, NewCell))
	{
		return;
	}
	if (!State().OverriddenEnvCells.Contains(Id))
	{
		TOptional<FAcEnvCell>& Original = State().OverriddenEnvCells.Add(Id);
		if (const FAcEnvCell* Cell = State().EnvCellsByCell.Find(Id))
		{
			Original.Emplace(*Cell);
		}
	}
	SetWorldDatEnvCell(Id, MoveTemp(NewCell));
	++State().DatRoomGeometryRevision;
}

TMap<uint32, TOptional<FAcEnvCell>> UAcWorldStreamer::FindChangedRooms(uint32 LandblockWord) const
{
	TMap<uint32, TOptional<FAcEnvCell>> Changed;
	if (!State().WorldDatOverlayGeneration)
	{
		return Changed;
	}
	for (const uint32 Id : State().PreparedOverlay.FindCellRecords(LandblockWord))
	{
		TOptional<FAcEnvCell> Room;
		if (IsEnvCellRecord(Id) && !State().PreparedOverlay.IsCellRecordPrepared(Id) && ReadServerRoom(Id, Room))
		{
			Changed.Add(Id, MoveTemp(Room));
		}
	}
	return Changed;
}

TSet<uint32> UAcWorldStreamer::FindChangedEnvironments() const
{
	TSet<uint32> Changed = State().NewEnvironments;
	for (const uint32 Id : State().ChangedPortalRecords)
	{
		if ((Id >> 24) == 0x0D)
		{
			Changed.Add(Id);
		}
	}
	return Changed;
}

bool UAcWorldStreamer::HasServerBuildingCells(uint32 LandblockWord) const
{
	if (!State().WorldDatOverlayGeneration)
	{
		return false;
	}
	if (const bool* bKnown = State().ServerBuildingBlocks.Find(LandblockWord))
	{
		return *bKnown;
	}
	bool bHasBuildings = false;
	for (const TPair<uint32, TOptional<FAcEnvCell>>& Room : FindChangedRooms(LandblockWord))
	{
		bHasBuildings |= Room.Value.IsSet() && Room.Value->bSeenOutside;
	}
	return State().ServerBuildingBlocks.Add(LandblockWord, bHasBuildings);
}

void UAcWorldStreamer::OverlayWorldDatEnvCells(uint32 LandblockWord, TMap<uint32, FAcEnvCell>& InOutCells) const
{
	for (TPair<uint32, TOptional<FAcEnvCell>>& Room : FindChangedRooms(LandblockWord))
	{
		if (Room.Value.IsSet())
		{
			InOutCells.Add(Room.Key, MoveTemp(Room.Value.GetValue()));
		}
		else
		{
			InOutCells.Remove(Room.Key);
		}
	}
}

void UAcWorldStreamer::RestoreWorldDatEnvCells()
{
	for (TPair<uint32, TOptional<FAcEnvCell>>& Entry : State().OverriddenEnvCells)
	{
		SetWorldDatEnvCell(Entry.Key, MoveTemp(Entry.Value));
	}
	State().OverriddenEnvCells.Reset();
	InvalidateDatRooms();
}

void UAcWorldStreamer::InvalidateDatRooms()
{
	for (const TPair<uint32, TSharedPtr<FAcDatMesh>>& Room : State().DatRooms)
	{
		RetireWorldDatEnvCellPresentation(Room.Key);
	}
	State().DatRooms.Reset();
	State().DatRoomEnvironments.Reset();
	State().PendingDungeonMapStart = 0;
	++State().DatRoomGeometryRevision;
}

void UAcWorldStreamer::RefreshDatRoomPortalOverlay()
{
	constexpr AcCore::EDatOverlayFile File = AcCore::EDatOverlayFile::Portal;
	if (AcCore::GetDatOverlayGeneration(File) == State().DatRoomPortalOverlayGeneration)
	{
		return;
	}
	const AcCore::FDatOverlayChanges Changes = AcCore::CollectDatOverlayChanges(File, State().DatRoomPortalOverlayGeneration);
	State().DatRoomPortalOverlayGeneration = Changes.Generation;
	if (Changes.bReset || !Changes.Ids.empty())
	{
		// Shapes and materials can share images and palettes across rooms. Reopen the
		// fallback inputs on a portal patch, including previous dependency misses.
		InvalidateDatRooms();
		InvalidateDatOutdoorMeshes();
		RefreshChangedModels(Changes);
	}
	if (Changes.bReset || std::find(Changes.Ids.begin(), Changes.Ids.end(), 0x13000000u) != Changes.Ids.end())
	{
		ResetDatOutdoors();
	}
}

void UAcWorldStreamer::RefreshWorldDatOverlay()
{
	if (!AcCore::AreWorldDatRequestsEnabled())
	{
		if (State().WorldDatOverlayGeneration)
		{
			RestoreWorldDatEnvCells();
			State().WorldDatOverlayGeneration = 0;
			State().DatRoomPortalOverlayGeneration = 0;
			ResetDatOutdoors();
		}
		return;
	}
	RefreshDatRoomPortalOverlay();
	if (AcCore::GetDatOverlayGeneration(AcCore::EDatOverlayFile::Cell) == State().WorldDatOverlayGeneration)
	{
		return;
	}
	const AcCore::FDatOverlayChanges Changes =
		AcCore::CollectDatOverlayChanges(AcCore::EDatOverlayFile::Cell, State().WorldDatOverlayGeneration);
	State().WorldDatOverlayGeneration = Changes.Generation;
	RefreshDatOutdoorOverlay(Changes);
	if (Changes.bReset)
	{
		State().ServerBuildingBlocks.Reset();
		RestoreWorldDatEnvCells();
		for (uint32 Block : State().LoadedEnvCellBlocks)
		{
			for (const uint32 Id : State().PreparedOverlay.FindCellRecords(Block))
			{
				ApplyWorldDatEnvCell(Id);
			}
		}
		return;
	}
	for (uint32 Id : Changes.Ids)
	{
		State().ServerBuildingBlocks.Remove(Id >> 16);
		ForgetOpenGround(Id >> 16); // read for blocks whose rooms are not loaded too
		if (State().LoadedEnvCellBlocks.Contains(Id >> 16))
		{
			ApplyWorldDatEnvCell(Id);
		}
	}
}

bool UAcWorldStreamer::ReadEnvCellBlockWithSidecars(uint32 LandblockWord, TMap<uint32, FAcEnvCell>& OutCells) const
{
	OutCells.Reset();
	TArray<TPair<uint16, FAcEnvCell>> Cells;
	uint32 Declared = 0;
	if (!ReadEnvCellBlock(LandblockWord, Cells, Declared))
	{
		return false;
	}
	for (TPair<uint16, FAcEnvCell>& Cell : Cells)
	{
		OutCells.Add((LandblockWord << 16) | Cell.Key, MoveTemp(Cell.Value));
	}
	State().EnvCellPortals->FillBlock(LandblockWord, OutCells);
	return true;
}

bool UAcWorldStreamer::FindEnvCellBlockSource(uint32 LandblockWord, AcEnvCellBlock::FSource& OutSource) const
{
	const FAcPlacementBin& Bin = State().EnvCellsBin;
	if (!Bin.IsBacked())
	{
		return false;
	}
	const FAcPlacementBin::FSpan* Span = Bin.Table.Find(LandblockWord);
	OutSource.Path = Bin.Path;
	OutSource.Span = Span ? *Span : FAcPlacementBin::FSpan{};
	OutSource.LandblockWord = LandblockWord;
	OutSource.PlacementRecordBytes = Bin.PlacementRecordBytes;
	OutSource.bHasPlacementIds = Bin.bHasPlacementIds;
	OutSource.Portals = State().EnvCellPortals;
	return true;
}

bool UAcWorldStreamer::SnapshotEnvCellBlock(uint32 LandblockWord, TArray<TPair<uint32, FAcEnvCell>>& OutCells) const
{
	OutCells.Reset();
	AcEnvCellBlock::FSource Source;
	return FindEnvCellBlockSource(LandblockWord, Source) && AcEnvCellBlock::Read(Source, OutCells);
}

const FString* UAcWorldStreamer::FindWorldDatDirectory() const
{
	const FAcBridgeReader* Reader = Subsystem ? Subsystem->GetReader() : nullptr;
	return Reader ? Reader->FindNativeDatDirectory() : nullptr;
}

const FAcEnvCell* UAcWorldStreamer::FindOrLoadNativeRoomCell(uint32 Id)
{
	if (const FAcEnvCell* Cell = State().EnvCellsByCell.Find(Id))
	{
		return Cell;
	}
	if (!State().WorldDatOverlayGeneration || !IsEnvCellRecord(Id) || State().OverriddenEnvCells.Contains(Id) ||
		AcCore::GetWorldDatRequest(Id) == AcCore::EWorldDatRequest::Pending)
	{
		return nullptr;
	}
	const FString* Directory = FindWorldDatDirectory();
	std::vector<uint8> Bytes;
	FAcEnvCell Cell;
	if (!Directory || Directory->IsEmpty() ||
		!AcCore::FDatContainer::ReadInstalledRecord(std::filesystem::path(*(*Directory / TEXT("client_cell_1.dat"))),
			Id, Bytes, 4 * 1024 * 1024) ||
		!DecodeStreamedEnvCell(Id, Bytes, Cell))
	{
		return nullptr;
	}
	State().EnvCellPortals->FillStreamedCellShape(Cell);
	State().OverriddenEnvCells.Add(Id);
	SetWorldDatEnvCell(Id, MoveTemp(Cell));
	return State().EnvCellsByCell.Find(Id);
}

bool UAcWorldStreamer::RequiresDatRoom(uint32 Id, const FAcEnvCell& Cell) const
{
	if (!State().WorldDatOverlayGeneration || !Assets)
	{
		return false;
	}
	if (State().ChangedPortalRecords.Contains(0x0D000000u | (Cell.ShapeKey >> 16)))
	{
		return true;
	}
	// Base room coverage comes from the local export. Server world sets carry the Remastered
	// biome fields; they do not vouch for the local EnvCell or its geometry.
	const bool bServerCell = State().OverriddenEnvCells.Contains(Id);
	bool bEnvironmentPatched = false;
	if (bServerCell)
	{
		// A zero read bound reports a stored record as Invalid without reading it.
		std::vector<uint8> Bytes;
		bEnvironmentPatched = AcCore::ReadDatOverlayRecord(AcCore::EDatOverlayFile::Portal,
			0x0D000000u | (Cell.ShapeKey >> 16), Bytes, 0) != AcCore::EDatOverlayRecord::Absent;
	}
	const TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe> Archive = Assets->GetRuntimeEnvCellArchive();
	// Named, so they outlive the TFunctionRefs that point at them.
	const auto HasShapeMesh = [&Archive](uint32 ShapeKey)
	{
		return Archive->Contains(EAcRuntimeContentKind::StaticMesh, ShapeKey, 0);
	};
	const auto HasSurfaceBinding = [&Archive](uint32 SurfaceId)
	{
		return Archive->Contains(EAcRuntimeContentKind::MaterialBinding, SurfaceId, 0);
	};
	const AcDatRoom::FExportCoverage Export{
		Assets->EnvCellShapeSlots.Find(Cell.ShapeKey), Archive.IsValid(), HasShapeMesh, HasSurfaceBinding};
	return AcDatRoom::RequiresDatRoom(Export, Cell.ShapeKey, Cell.Surfaces, bServerCell, bEnvironmentPatched);
}

const AcCore::FDatCellStruct* UAcWorldStreamer::FindDatRoomShape(uint32 ShapeKey)
{
	const uint32 EnvironmentId = 0x0D000000u | (ShapeKey >> 16);
	if (!State().DatRoomEnvironments.Contains(EnvironmentId))
	{
		if (State().DatRoomEnvironments.Num() >= 24)
		{
			State().DatRoomEnvironments.Reset();
		}
		const FString* Directory = FindWorldDatDirectory();
		if (!Directory || Directory->IsEmpty())
		{
			return nullptr;
		}
		TSharedPtr<AcCore::FDatEnvironment>& Environment = State().DatRoomEnvironments.Add(EnvironmentId);
		std::vector<uint8> Bytes;
		if (AcDatRoom::ReadPortalRecord(
			std::filesystem::path(*(*Directory / TEXT("client_portal.dat"))), EnvironmentId, Bytes))
		{
			TSharedPtr<AcCore::FDatEnvironment> Decoded = MakeShared<AcCore::FDatEnvironment>();
			if (AcCore::DecodeDatEnvironmentDrawing(Bytes.data(), Bytes.size(), *Decoded) && Decoded->Id == EnvironmentId)
			{
				Environment = MoveTemp(Decoded);
			}
		}
	}
	const TSharedPtr<AcCore::FDatEnvironment>& Environment = State().DatRoomEnvironments.FindChecked(EnvironmentId);
	if (!Environment)
	{
		return nullptr;
	}
	const auto Shape = Environment->Cells.find(ShapeKey & 0xFFFFu);
	return Shape != Environment->Cells.end() ? &Shape->second : nullptr;
}

const FAcDatMesh* UAcWorldStreamer::ResolveDatRoom(uint32 Id, const FAcEnvCell& Cell)
{
	if (const TSharedPtr<FAcDatMesh>* Room = State().DatRooms.Find(Id))
	{
		return Room->Get();
	}
	if (!RequiresDatRoom(Id, Cell))
	{
		return nullptr;
	}
	TSharedPtr<FAcDatMesh> Room = MakeShared<FAcDatMesh>();
	const FString* Directory = FindWorldDatDirectory();
	if (!Directory || Directory->IsEmpty())
	{
		return nullptr;
	}
	if (const AcCore::FDatCellStruct* Shape = FindDatRoomShape(Cell.ShapeKey))
	{
		FAcRuntimeStaticMeshData Geometry;
		FAcEnvCell DrawCell;
		DrawCell.Surfaces = Cell.Surfaces;
		AcDatRoom::FillGeometry(*Shape, DrawCell, &Geometry);
		Room->Build(*this, std::filesystem::path(*(*Directory / TEXT("client_portal.dat"))), Geometry, Id);
	}
	return State().DatRooms.Add(Id, MoveTemp(Room)).Get();
}

bool UAcWorldStreamer::SnapshotNativeDungeonMap(uint32 LandblockWord, uint16 StartCell,
	TArray<TPair<uint32, FAcEnvCell>>& OutCells, bool& bOutPending)
{
	OutCells.Reset();
	bOutPending = false;
	const uint32 Block = LandblockWord << 16;
	const uint32 Start = Block | StartCell;
	const uint64 Generation = AcCore::GetDatOverlayGeneration(AcCore::EDatOverlayFile::Cell);
	if (State().PendingDungeonMapStart == Start && State().PendingDungeonMapGeneration == Generation)
	{
		bOutPending = true;
		return false;
	}
	EnsureEnvCellBlockLoaded(LandblockWord);
	TSet<uint32> Visited;
	TArray<uint32> Frontier = {Start};
	const FString* Directory = FindWorldDatDirectory();
	const std::filesystem::path InstalledCellDat = Directory && !Directory->IsEmpty()
		? std::filesystem::path(*(*Directory / TEXT("client_cell_1.dat"))) : std::filesystem::path{};
	while (!Frontier.IsEmpty())
	{
		const uint32 Id = Frontier.Pop(EAllowShrinking::No);
		if (!IsEnvCellRecord(Id) || Visited.Contains(Id))
		{
			continue;
		}
		Visited.Add(Id);
		FAcEnvCell Decoded;
		const FAcEnvCell* Cell = State().EnvCellsByCell.Find(Id);
		if (!Cell && AcCore::GetWorldDatRequest(Id) == AcCore::EWorldDatRequest::Pending)
		{
			bOutPending = true;
			continue;
		}
		if (!Cell && AcCore::GetWorldDatRequest(Id) != AcCore::EWorldDatRequest::Failed)
		{
			std::vector<uint8> Bytes;
			const AcCore::EDatOverlayRecord Overlay = AcCore::ReadWorldDatOverlayRecord(Id, Bytes);
			if (Overlay == AcCore::EDatOverlayRecord::Available || (Overlay == AcCore::EDatOverlayRecord::Absent &&
				!InstalledCellDat.empty() && AcCore::FDatContainer::ReadInstalledRecord(InstalledCellDat, Id, Bytes, 4 * 1024 * 1024)))
			{
				if (DecodeStreamedEnvCell(Id, Bytes, Decoded))
				{
					State().EnvCellPortals->FillStreamedCellShape(Decoded);
					Cell = &Decoded;
				}
			}
			else if (Overlay == AcCore::EDatOverlayRecord::Absent || Overlay == AcCore::EDatOverlayRecord::Purged)
			{
				const AcCore::EWorldDatRequest Request = AcCore::RequestWorldDatRecord(Id);
				bOutPending |= Request == AcCore::EWorldDatRequest::Pending || Request == AcCore::EWorldDatRequest::Available;
			}
		}
		if (!Cell)
		{
			continue;
		}
		FAcEnvCell& Mapped = OutCells.Emplace_GetRef(Id, *Cell).Value;
		if (RequiresDatRoom(Id, *Cell) || Mapped.Patches.IsEmpty())
		{
			if (const AcCore::FDatCellStruct* Shape = FindDatRoomShape(Mapped.ShapeKey))
			{
				AcDatRoom::FillGeometry(*Shape, Mapped);
			}
		}
		if (!Cell->bSeenOutside)
		{
			for (const FAcEnvCellPortal& Portal : Cell->Portals)
			{
				Frontier.Add(Block | Portal.OtherCell);
			}
		}
	}
	if (const TArray<uint16>* Buildings = State().BuildingCellsByBlock.Find(LandblockWord); Buildings && !Buildings->IsEmpty())
	{
		const uint32 Building = Block | (*Buildings)[0];
		if (!Visited.Contains(Building))
		{
			OutCells.Emplace(Building, State().EnvCellsByCell.FindChecked(Building));
		}
	}
	State().PendingDungeonMapStart = bOutPending ? Start : 0;
	State().PendingDungeonMapGeneration = Generation;
	return !bOutPending && !OutCells.IsEmpty();
}
