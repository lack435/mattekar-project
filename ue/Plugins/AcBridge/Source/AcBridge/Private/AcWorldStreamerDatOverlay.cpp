#include "AcWorldStreamer.h"

#include "AcCore/AcDatContainer.h"
#include "AcCore/AcDatOverlay.h"
#include "AcCore/AcPhysicsDat.h"
#include "AcNativeDatDirectory.h"
#include "GameFramework/Actor.h"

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
		EnvCellPortals.FillStreamedCellShape(Decoded);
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
}

void UAcWorldStreamer::RestoreWorldDatEnvCells()
{
	for (TPair<uint32, TOptional<FAcEnvCell>>& Entry : OverriddenEnvCells)
	{
		SetWorldDatEnvCell(Entry.Key, MoveTemp(Entry.Value));
	}
	OverriddenEnvCells.Reset();
}

void UAcWorldStreamer::RefreshWorldDatOverlay()
{
	if (!AcCore::AreWorldDatRequestsEnabled())
	{
		return;
	}
	if (AcCore::GetDatOverlayGeneration(AcCore::EDatOverlayFile::Cell) == WorldDatOverlayGeneration)
	{
		return;
	}
	const AcCore::FDatOverlayChanges Changes =
		AcCore::CollectDatOverlayChanges(AcCore::EDatOverlayFile::Cell, WorldDatOverlayGeneration);
	WorldDatOverlayGeneration = Changes.Generation;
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
	FString InstalledCellDat;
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
			if (Overlay == AcCore::EDatOverlayRecord::Absent && InstalledCellDat.IsEmpty())
			{
				InstalledCellDat = AcResolveNativeDatDirectory() / TEXT("client_cell_1.dat");
			}
			if (Overlay == AcCore::EDatOverlayRecord::Available || (Overlay == AcCore::EDatOverlayRecord::Absent &&
				AcCore::FDatContainer::ReadInstalledRecord(std::filesystem::path(*InstalledCellDat), Id, Bytes)))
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
		OutCells.Emplace(Id, *Cell);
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
