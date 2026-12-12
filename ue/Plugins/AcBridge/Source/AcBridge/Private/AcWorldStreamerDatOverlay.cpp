#include "AcWorldStreamer.h"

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
	DatRooms.Remove(Id);
	const uint32 Block = Id >> 16;
	const uint16 Index = static_cast<uint16>(Id);
	if (TArray<uint16>* Buildings = BuildingCellsByBlock.Find(Block))
	{
		Buildings->Remove(Index);
		if (Buildings->IsEmpty())
		{
			BuildingCellsByBlock.Remove(Block);
		}
	}
	if (Cell.IsSet())
	{
		if (Cell->bSeenOutside)
		{
			BuildingCellsByBlock.FindOrAdd(Block).Add(Index);
		}
		EnvCellsByCell.Add(Id, MoveTemp(Cell.GetValue()));
	}
	else
	{
		EnvCellsByCell.Remove(Id);
	}
	RetireWorldDatEnvCellPresentation(Id);
}

void UAcWorldStreamer::RetireWorldDatEnvCellPresentation(uint32 Id)
{
	CancelPendingEnvCell(Id);
	TArray<TWeakObjectPtr<AActor>> Actors;
	if (EnvCellActors.RemoveAndCopyValue(Id, Actors))
	{
		for (TWeakObjectPtr<AActor>& Weak : Actors)
		{
			ShellSpawnTransforms.Remove(Weak);
			if (AActor* Actor = Weak.Get())
			{
				RetireActor(*Actor);
			}
		}
	}
	EnvCellSetupMeshGenerations.Remove(Id);
	EnvCellContextualMeshGenerations.Remove(Id);
	EnvCellContainedStatics.Remove(Id);
	EnvCellRoomOverlap.Forget(Id); // the record changed: its room is measured again when it builds
	StreamSteadyKey = {};
}

void UAcWorldStreamer::ApplyWorldDatEnvCell(uint32 Id)
{
	if (!IsEnvCellRecord(Id))
	{
		return;
	}
	std::vector<uint8> Bytes;
	const AcCore::EDatOverlayRecord Record = AcCore::ReadWorldDatOverlayRecord(Id, Bytes);
	TOptional<FAcEnvCell> NewCell;
	if (Record != AcCore::EDatOverlayRecord::Purged)
	{
		FAcEnvCell Decoded;
		if (Record != AcCore::EDatOverlayRecord::Available || !DecodeStreamedEnvCell(Id, Bytes, Decoded))
		{
			return;
		}
		NewCell.Emplace(MoveTemp(Decoded));
	}
	if (!OverriddenEnvCells.Contains(Id))
	{
		TOptional<FAcEnvCell>& Original = OverriddenEnvCells.Add(Id);
		if (const FAcEnvCell* Cell = EnvCellsByCell.Find(Id))
		{
			Original.Emplace(*Cell);
		}
	}
	SetWorldDatEnvCell(Id, MoveTemp(NewCell));
	++DatRoomGeometryRevision;
}

void UAcWorldStreamer::RestoreWorldDatEnvCells()
{
	for (TPair<uint32, TOptional<FAcEnvCell>>& Entry : OverriddenEnvCells)
	{
		SetWorldDatEnvCell(Entry.Key, MoveTemp(Entry.Value));
	}
	OverriddenEnvCells.Reset();
	InvalidateDatRooms();
}

void UAcWorldStreamer::InvalidateDatRooms()
{
	for (const TPair<uint32, TSharedPtr<FAcDatMesh>>& Room : DatRooms)
	{
		RetireWorldDatEnvCellPresentation(Room.Key);
	}
	DatRooms.Reset();
	DatRoomEnvironments.Reset();
	PendingDungeonMapStart = 0;
	++DatRoomGeometryRevision;
}

void UAcWorldStreamer::RefreshDatRoomPortalOverlay()
{
	constexpr AcCore::EDatOverlayFile File = AcCore::EDatOverlayFile::Portal;
	if (AcCore::GetDatOverlayGeneration(File) == DatRoomPortalOverlayGeneration)
	{
		return;
	}
	const AcCore::FDatOverlayChanges Changes = AcCore::CollectDatOverlayChanges(File, DatRoomPortalOverlayGeneration);
	DatRoomPortalOverlayGeneration = Changes.Generation;
	if (Changes.bReset || !Changes.Ids.empty())
	{
		// Shapes and materials can share images and palettes across rooms. Reopen the
		// fallback inputs on a portal patch, including previous dependency misses.
		InvalidateDatRooms();
		InvalidateDatOutdoorMeshes();
		SharedBuildingChecks.Reset();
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
		if (WorldDatOverlayGeneration)
		{
			RestoreWorldDatEnvCells();
			WorldDatOverlayGeneration = 0;
			DatRoomPortalOverlayGeneration = 0;
			ResetDatOutdoors();
		}
		return;
	}
	RefreshDatRoomPortalOverlay();
	if (AcCore::GetDatOverlayGeneration(AcCore::EDatOverlayFile::Cell) == WorldDatOverlayGeneration)
	{
		return;
	}
	const AcCore::FDatOverlayChanges Changes =
		AcCore::CollectDatOverlayChanges(AcCore::EDatOverlayFile::Cell, WorldDatOverlayGeneration);
	WorldDatOverlayGeneration = Changes.Generation;
	RefreshDatOutdoorOverlay(Changes);
	if (Changes.bReset)
	{
		RestoreWorldDatEnvCells();
		for (uint32 Block : LoadedEnvCellBlocks)
		{
			for (uint32 Id : AcCore::GetWorldDatOverlayIds(Block << 16))
			{
				ApplyWorldDatEnvCell(Id);
			}
		}
		return;
	}
	for (uint32 Id : Changes.Ids)
	{
		if (LoadedEnvCellBlocks.Contains(Id >> 16))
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
	EnvCellPortals.FillBlock(LandblockWord, OutCells);
	return true;
}

bool UAcWorldStreamer::SnapshotEnvCellBlock(uint32 LandblockWord, TArray<TPair<uint32, FAcEnvCell>>& OutCells) const
{
	OutCells.Reset();
	TMap<uint32, FAcEnvCell> ByCell;
	if (!EnvCellsBin.IsBacked() || !ReadEnvCellBlockWithSidecars(LandblockWord, ByCell))
	{
		return false;
	}
	// A fresh map without removals iterates in insertion order: the export's file order.
	OutCells.Reserve(ByCell.Num());
	for (TPair<uint32, FAcEnvCell>& Cell : ByCell)
	{
		OutCells.Emplace(Cell.Key, MoveTemp(Cell.Value));
	}
	return true;
}

const FString* UAcWorldStreamer::FindWorldDatDirectory() const
{
	const FAcBridgeReader* Reader = Subsystem ? Subsystem->GetReader() : nullptr;
	return Reader ? Reader->FindNativeDatDirectory() : nullptr;
}

const FAcEnvCell* UAcWorldStreamer::FindOrLoadNativeRoomCell(uint32 Id)
{
	if (const FAcEnvCell* Cell = EnvCellsByCell.Find(Id))
	{
		return Cell;
	}
	if (!WorldDatOverlayGeneration || !IsEnvCellRecord(Id) || OverriddenEnvCells.Contains(Id) ||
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
	OverriddenEnvCells.Add(Id);
	SetWorldDatEnvCell(Id, MoveTemp(Cell));
	return EnvCellsByCell.Find(Id);
}

bool UAcWorldStreamer::RequiresDatRoom(uint32 Id, const FAcEnvCell& Cell) const
{
	if (!WorldDatOverlayGeneration || !Assets)
	{
		return false;
	}
	// Base room coverage comes from the local export. Server world sets carry the Remastered
	// biome fields; they do not vouch for the local EnvCell or its geometry.
	const TMap<FName, int32>* Slots = Assets->EnvCellShapeSlots.Find(Cell.ShapeKey);
	if (OverriddenEnvCells.Contains(Id) || !Slots)
	{
		return true;
	}
	const TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe> Archive = Assets->GetRuntimeEnvCellArchive();
	if (!Archive)
	{
		return false; // Legacy cooked installation with this shape's slot table.
	}
	if (!Archive->Contains(EAcRuntimeContentKind::StaticMesh, Cell.ShapeKey, 0))
	{
		return true;
	}
	for (const TPair<FName, int32>& Slot : *Slots)
	{
		if (!Cell.Surfaces.IsValidIndex(Slot.Value) ||
			!Archive->Contains(EAcRuntimeContentKind::MaterialBinding, Cell.Surfaces[Slot.Value], 0))
		{
			return true;
		}
	}
	return false;
}

const AcCore::FDatCellStruct* UAcWorldStreamer::FindDatRoomShape(uint32 ShapeKey)
{
	const uint32 EnvironmentId = 0x0D000000u | (ShapeKey >> 16);
	if (!DatRoomEnvironments.Contains(EnvironmentId))
	{
		if (DatRoomEnvironments.Num() >= 24)
		{
			DatRoomEnvironments.Reset();
		}
		const FString* Directory = FindWorldDatDirectory();
		if (!Directory || Directory->IsEmpty())
		{
			return nullptr;
		}
		TSharedPtr<AcCore::FDatEnvironment>& Environment = DatRoomEnvironments.Add(EnvironmentId);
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
	const TSharedPtr<AcCore::FDatEnvironment>& Environment = DatRoomEnvironments.FindChecked(EnvironmentId);
	if (!Environment)
	{
		return nullptr;
	}
	const auto Shape = Environment->Cells.find(ShapeKey & 0xFFFFu);
	return Shape != Environment->Cells.end() ? &Shape->second : nullptr;
}

const FAcDatMesh* UAcWorldStreamer::ResolveDatRoom(uint32 Id, const FAcEnvCell& Cell)
{
	if (const TSharedPtr<FAcDatMesh>* Room = DatRooms.Find(Id))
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
	return DatRooms.Add(Id, MoveTemp(Room)).Get();
}

bool UAcWorldStreamer::SnapshotNativeDungeonMap(uint32 LandblockWord, uint16 StartCell,
	TArray<TPair<uint32, FAcEnvCell>>& OutCells, bool& bOutPending)
{
	OutCells.Reset();
	bOutPending = false;
	const uint32 Block = LandblockWord << 16;
	const uint32 Start = Block | StartCell;
	const uint64 Generation = AcCore::GetDatOverlayGeneration(AcCore::EDatOverlayFile::Cell);
	if (PendingDungeonMapStart == Start && PendingDungeonMapGeneration == Generation)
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
		const FAcEnvCell* Cell = EnvCellsByCell.Find(Id);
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
					EnvCellPortals.FillStreamedCellShape(Decoded);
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
	if (const TArray<uint16>* Buildings = BuildingCellsByBlock.Find(LandblockWord); Buildings && !Buildings->IsEmpty())
	{
		const uint32 Building = Block | (*Buildings)[0];
		if (!Visited.Contains(Building))
		{
			OutCells.Emplace(Building, EnvCellsByCell.FindChecked(Building));
		}
	}
	PendingDungeonMapStart = bOutPending ? Start : 0;
	PendingDungeonMapGeneration = Generation;
	return !bOutPending && !OutCells.IsEmpty();
}
