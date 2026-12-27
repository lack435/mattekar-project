#include "AcOriginalViewIndoor.h"
#include "AcOriginalViewTerrain.h"
#include "AcOriginalViewDatSource.h"

#include "AcCore/AcDatContainer.h"
#include "AcCore/AcDatOverlay.h"
#include "AcCore/AcPhysicsDat.h"
#include "Util/AcFrameMath.h"

#include "Async/Async.h"
#include "Async/TaskGraphInterfaces.h"
#include "Containers/Set.h"
#include "HAL/CriticalSection.h"
#include "Misc/CoreMiscDefines.h"
#include "Misc/ScopeLock.h"
#include "Tasks/Task.h"

using AcCore::FDatBuilding;
using AcCore::FDatCellStruct;
using AcCore::FDatEnvCell;
using AcCore::FDatFrame;
using AcCore::FDatGfxObjDrawing;
using AcCore::FDatPolygon;
using AcCore::FDatVector;
using AcOriginalView::FPortalWindow;

namespace
{
	struct FOriginalViewOpening
	{
		TArray<FVector> Points;
		double CameraPlaneMeters = 0.0;
		double DistanceSquared = 0.0;
	};

	struct FOriginalViewEntrance
	{
		uint32 Cell = 0;
		int32 Reciprocal = INDEX_NONE;
		FDatFrame Frame;
		uint16 Flags = 0;
		TArray<uint16> Candidates;
		TArray<FDatVector> Vertices;
	};

	struct FOriginalViewPortalVisit
	{
		uint32 Cell = 0;
		int32 Reciprocal = INDEX_NONE;
		double DistanceSquared = 0.0;
		FPortalWindow Window;
	};

	struct FIndoorDatReleasePool
	{
		FCriticalSection Mutex;
		TArray<UE::Tasks::FTask> Releases;
		bool bClosed = false;
	};
}

static FIndoorDatReleasePool& IndoorDatReleasePool()
{
	static FIndoorDatReleasePool Pool;
	return Pool;
}

static FVector OriginalViewDatVector(const FDatVector& Vector)
{
	return FVector(Vector.X, Vector.Y, Vector.Z);
}

static FVector OriginalViewAbsoluteMeters(const FVector& Position)
{
	return FVector(Position.X, -Position.Y, Position.Z) / AcUtil::AcToUe;
}

static FVector OriginalViewBlockOrigin(uint32 Block)
{
	return FVector((Block >> 8) * AcUtil::AcLandblockMeters, (Block & 0xff) * AcUtil::AcLandblockMeters, 0.0);
}

static FTransform OriginalViewDatTransform(const FDatFrame& Frame, uint32 Block)
{
	return FTransform(FQuat(Frame.X, Frame.Y, Frame.Z, Frame.W).GetNormalized(),
		OriginalViewBlockOrigin(Block) + OriginalViewDatVector(Frame.Origin));
}

static TArray<FDatVector> OriginalViewPortalVertices(const std::map<uint16_t, FDatVector>& Vertices,
	const std::map<uint16_t, FDatPolygon>& Polygons, uint16 PolygonId)
{
	const auto Polygon = Polygons.find(PolygonId);
	if (Polygon == Polygons.end())
	{
		return {};
	}
	TArray<FDatVector> Points;
	for (const int16_t Id : Polygon->second.VertexIds)
	{
		const auto Vertex = Vertices.find(static_cast<uint16>(Id));
		if (Vertex == Vertices.end())
		{
			return {};
		}
		Points.Add(Vertex->second);
	}
	return Points;
}

static FOriginalViewOpening OriginalViewOpening(TConstArrayView<FDatVector> Vertices,
	const FDatFrame& Frame, uint32 Cell, const FVector& CameraMeters)
{
	FOriginalViewOpening Result;
	if (Vertices.Num() < 3)
	{
		return Result;
	}
	const FTransform Transform = OriginalViewDatTransform(Frame, Cell >> 16);
	const FVector First = OriginalViewDatVector(Vertices[0]);
	FVector Normal = FVector::ZeroVector;
	for (int32 Index = 2; Index < Vertices.Num(); ++Index)
	{
		Normal += FVector::CrossProduct(OriginalViewDatVector(Vertices[Index - 1]) - First,
			OriginalViewDatVector(Vertices[Index]) - First);
	}
	if (!Normal.Normalize())
	{
		return Result;
	}
	double PlaneDistance = 0.0;
	Result.DistanceSquared = TNumericLimits<double>::Max();
	for (const FDatVector& Point : Vertices)
	{
		const FVector Local = OriginalViewDatVector(Point);
		PlaneDistance += FVector::DotProduct(Normal, Local);
		const FVector Relative = Transform.TransformPosition(Local) - CameraMeters;
		Result.Points.Emplace(Relative.X * AcUtil::AcToUe, -Relative.Y * AcUtil::AcToUe, Relative.Z * AcUtil::AcToUe);
		Result.DistanceSquared = FMath::Min(Result.DistanceSquared, Relative.SizeSquared());
	}
	Result.CameraPlaneMeters = FVector::DotProduct(Normal, Transform.InverseTransformPosition(CameraMeters))
		- PlaneDistance / Vertices.Num();
	return Result;
}

static bool AddOriginalViewWindow(TArray<FPortalWindow>& Windows, const FPortalWindow& Candidate)
{
	if (Candidate.IsEmpty() || Windows.ContainsByPredicate([&Candidate](const FPortalWindow& Window)
	{
		return AcOriginalView::IsPortalWindowContained(Candidate, Window);
	}))
	{
		return false;
	}
	Windows.RemoveAll([&Candidate](const FPortalWindow& Window)
	{
		return AcOriginalView::IsPortalWindowContained(Window, Candidate);
	});
	Windows.Add(Candidate);
	return true;
}

class AcOriginalView::FIndoor::FSource final
{
public:
	enum class EOpenState : uint8
	{
		Loading,
		Ready,
		Unavailable,
	};

	explicit FSource(const FDatSource& InDatSource) : DatSource(InDatSource) {}
	~FSource();
	EOpenState Open();
	bool Build(uint32 PlayerCell, uint32 ViewerCell, const FVector& AbsoluteCamera, const FMatrix44f& ViewProjection,
		FRoomViews& OutViews);
#if WITH_DEV_AUTOMATION_TESTS
	void SetTestFixture(TArray<FDatEnvCell>&& TestCells, TArray<AcCore::FDatEnvironment>&& TestShapes,
		TConstArrayView<FTestBuildingEntrance> TestEntrances);
#endif

private:
	const FDatEnvCell* FindCell(uint32 CellId);
	bool ReadCellRecord(uint32 Id, std::vector<uint8>& OutBytes) const;
	const FDatCellStruct* FindShape(const FDatEnvCell& Cell);
	const TArray<FOriginalViewEntrance>& FindEntrances(uint32 Block);
	void LoadBuilding(uint32 Block, const FDatBuilding& Building, TArray<FOriginalViewEntrance>& OutEntrances);
	uint32 FindViewer(uint32 PlayerCell, TConstArrayView<uint32> Blocks, const FVector& CameraMeters);
	bool IsPointInCell(uint32 CellId, const FVector& PointMeters);
	void Walk(FOriginalViewPortalVisit Root, TConstArrayView<uint16> Candidates, const FVector& CameraMeters,
		const FMatrix44f& ViewProjection, FRoomViews& OutViews, bool bCollectLandscape, bool bFromLandscape);
	void VisitOpenings(const FDatEnvCell& Cell, const FOriginalViewPortalVisit& Visit,
		const TSet<uint32>& Available, const FVector& CameraMeters, const FMatrix44f& ViewProjection,
		TArray<FOriginalViewPortalVisit>& Pending, FRoomViews& OutViews, bool bCollectLandscape);
	FOriginalViewOpening CellOpening(const FDatEnvCell& Cell, uint16 PolygonId, const FVector& CameraMeters);
	void SeedFromBuildings(TConstArrayView<uint32> Blocks, TConstArrayView<FPortalWindow> Apertures,
		const FVector& CameraMeters, const FMatrix44f& ViewProjection, FRoomViews& OutViews);

	struct FFiles
	{
		AcCore::FDatContainer Cell;
		AcCore::FDatContainer Portal;
	};

	FDatSource DatSource;
	TUniquePtr<FFiles> Files;
	TFuture<TUniquePtr<FFiles>> PendingFiles;
	TMap<uint32, TUniquePtr<FDatEnvCell>> Cells;
	TMap<uint32, TUniquePtr<AcCore::FDatEnvironment>> Shapes;
	TMap<uint32, TArray<FOriginalViewEntrance>> Entrances;
	uint32 CacheBlock = MAX_uint32;
	uint32 LastViewerCell = 0;
	uint64 OverlayGeneration = 0;
	bool bTriedOpen = false;
#if WITH_DEV_AUTOMATION_TESTS
	bool bUseTestFixture = false;
#endif
};

AcOriginalView::FIndoor::FSource::~FSource()
{
	if (!Files && PendingFiles.IsValid() && PendingFiles.IsReady())
	{
		Files = PendingFiles.Consume();
	}
	const bool bHasPending = PendingFiles.IsValid();
	if ((Files || bHasPending) && !IsEngineExitRequested() && FTaskGraphInterface::IsRunning())
	{
		FIndoorDatReleasePool& Pool = IndoorDatReleasePool();
		FScopeLock Lock(&Pool.Mutex);
		if (!Pool.bClosed)
		{
			Pool.Releases.RemoveAllSwap([](const UE::Tasks::FTask& Task) { return Task.IsCompleted(); });
			FFiles* RawFiles = Files.Release();
			TFuture<TUniquePtr<FFiles>>* RawPending = bHasPending
				? new TFuture<TUniquePtr<FFiles>>(MoveTemp(PendingFiles))
				: nullptr;
			Pool.Releases.Add(UE::Tasks::Launch(UE_SOURCE_LOCATION, [RawFiles, RawPending]()
			{
				delete RawFiles;
				if (RawPending)
				{
					RawPending->Wait();
					delete RawPending;
				}
			}));
			return;
		}
	}
	if (PendingFiles.IsValid())
	{
		PendingFiles.Wait();
		PendingFiles = {};
	}
	Files.Reset();
}

AcOriginalView::FIndoor::FSource::EOpenState AcOriginalView::FIndoor::FSource::Open()
{
#if WITH_DEV_AUTOMATION_TESTS
	if (bUseTestFixture)
	{
		return EOpenState::Ready;
	}
#endif
	if (!bTriedOpen)
	{
		bTriedOpen = true;
		if (!DatSource.Directory.IsEmpty())
		{
			// The job owns its inputs and files so an interrupted entry can release this source.
			PendingFiles = Async(EAsyncExecution::ThreadPool, [Dat = DatSource]() -> TUniquePtr<FFiles>
			{
				TUniquePtr<FFiles> Opened = MakeUnique<FFiles>();
				// Streamed records are read by ID in ReadCellRecord, above the installed cell DAT.
				if (!Opened->Cell.OpenInstalled(*(Dat.Directory / TEXT("client_cell_1.dat"))) ||
					!Dat.Open(Opened->Portal, TEXT("client_portal.dat")))
				{
					return nullptr;
				}
				return Opened;
			});
		}
	}
	if (PendingFiles.IsValid())
	{
		if (!PendingFiles.IsReady())
		{
			return EOpenState::Loading;
		}
		Files = PendingFiles.Consume();
	}
	return Files ? EOpenState::Ready : EOpenState::Unavailable;
}

bool AcOriginalView::FIndoor::FSource::ReadCellRecord(uint32 Id, std::vector<uint8>& OutBytes) const
{
	if (DatSource.bNative)
	{
		const AcCore::EDatOverlayRecord Record = AcCore::ReadWorldDatOverlayRecord(Id, OutBytes);
		if (Record != AcCore::EDatOverlayRecord::Absent)
		{
			return Record == AcCore::EDatOverlayRecord::Available;
		}
	}
	return Files->Cell.ReadBytes(Id, OutBytes);
}

const FDatEnvCell* AcOriginalView::FIndoor::FSource::FindCell(uint32 CellId)
{
	if (const TUniquePtr<FDatEnvCell>* Existing = Cells.Find(CellId))
	{
		return Existing->Get();
	}
#if WITH_DEV_AUTOMATION_TESTS
	if (bUseTestFixture)
	{
		return nullptr;
	}
#endif
	std::vector<uint8_t> Bytes;
	TUniquePtr<FDatEnvCell> Cell = MakeUnique<FDatEnvCell>();
	if (!ReadCellRecord(CellId, Bytes) || !AcCore::DecodeDatEnvCell(Bytes.data(), Bytes.size(), *Cell) || Cell->Id != CellId)
	{
		Cell.Reset();
	}
	return Cells.Add(CellId, MoveTemp(Cell)).Get();
}

const FDatCellStruct* AcOriginalView::FIndoor::FSource::FindShape(const FDatEnvCell& Cell)
{
	TUniquePtr<AcCore::FDatEnvironment>* Environment = Shapes.Find(Cell.EnvironmentId);
	if (!Environment)
	{
#if WITH_DEV_AUTOMATION_TESTS
		if (bUseTestFixture)
		{
			return nullptr;
		}
#endif
		std::vector<uint8_t> Bytes;
		TUniquePtr<AcCore::FDatEnvironment> Loaded = MakeUnique<AcCore::FDatEnvironment>();
		if (!Files->Portal.ReadBytes(Cell.EnvironmentId, Bytes) ||
			!AcCore::DecodeDatEnvironment(Bytes.data(), Bytes.size(), *Loaded))
		{
			Loaded.Reset();
		}
		Environment = &Shapes.Add(Cell.EnvironmentId, MoveTemp(Loaded));
	}
	if (!*Environment)
	{
		return nullptr;
	}
	const auto Shape = (*Environment)->Cells.find(Cell.CellStructure);
	return Shape == (*Environment)->Cells.end() ? nullptr : &Shape->second;
}

void AcOriginalView::FIndoor::FSource::LoadBuilding(uint32 Block, const FDatBuilding& Building,
	TArray<FOriginalViewEntrance>& OutEntrances)
{
	uint32 Model = Building.ModelId;
	std::vector<uint8_t> Bytes;
	if ((Model >> 24) == 2)
	{
		AcCore::FDatSetup Setup;
		if (!Files->Portal.ReadBytes(Model, Bytes) || !AcCore::DecodeDatSetup(Bytes.data(), Bytes.size(), Setup) || Setup.Parts.empty())
		{
			return;
		}
		Model = Setup.Parts.front();
	}
	FDatGfxObjDrawing Drawing;
	if (!Files->Portal.ReadBytes(Model, Bytes) || !AcCore::DecodeDatGfxObjDrawing(Bytes.data(), Bytes.size(), Drawing))
	{
		return;
	}
	for (const AcCore::FDatDrawingPortal& Portal : Drawing.Portals)
	{
		if (Portal.EntranceIndex < 0 || static_cast<size_t>(Portal.EntranceIndex) >= Building.Entrances.size())
		{
			continue;
		}
		const AcCore::FDatBuildingEntrance& Entrance = Building.Entrances[Portal.EntranceIndex];
		TArray<FDatVector> Vertices = OriginalViewPortalVertices(Drawing.Vertices, Drawing.Polygons, Portal.PolygonId);
		if (Vertices.Num() >= 3)
		{
			FOriginalViewEntrance& Result = OutEntrances.AddDefaulted_GetRef();
			Result.Cell = (Block << 16) | Entrance.OtherCellId;
			Result.Reciprocal = Entrance.OtherPortalId;
			Result.Frame = Building.Position;
			Result.Flags = Entrance.Flags;
			Result.Vertices = MoveTemp(Vertices);
			for (const uint16 Cell : Entrance.VisibleCells)
			{
				Result.Candidates.Add(Cell);
			}
		}
	}
}

const TArray<FOriginalViewEntrance>& AcOriginalView::FIndoor::FSource::FindEntrances(uint32 Block)
{
	if (const TArray<FOriginalViewEntrance>* Existing = Entrances.Find(Block))
	{
		return *Existing;
	}
	TArray<FOriginalViewEntrance>& Result = Entrances.Add(Block);
#if WITH_DEV_AUTOMATION_TESTS
	if (bUseTestFixture)
	{
		return Result;
	}
#endif
	std::vector<uint8_t> Bytes;
	std::vector<FDatBuilding> Buildings;
	if (ReadCellRecord((Block << 16) | 0xfffeu, Bytes) &&
		AcCore::DecodeDatBuildingEntrances(Bytes.data(), Bytes.size(), Buildings))
	{
		for (const FDatBuilding& Building : Buildings)
		{
			if (!Building.Entrances.empty())
			{
				LoadBuilding(Block, Building, Result);
			}
		}
	}
	return Result;
}

uint32 AcOriginalView::FIndoor::FSource::FindViewer(uint32 PlayerCell, TConstArrayView<uint32> Blocks,
	const FVector& CameraMeters)
{
	TArray<uint32> Candidates;
	const auto AddCellAndVisible = [this, &Candidates](uint32 CellId)
	{
		if ((CellId & 0xffffu) < 0x100u)
		{
			return;
		}
		Candidates.AddUnique(CellId);
		if (const FDatEnvCell* Cell = FindCell(CellId))
		{
			for (const uint16 Neighbor : Cell->VisibleCells)
			{
				Candidates.AddUnique((CellId & 0xffff0000u) | Neighbor);
			}
		}
	};
	AddCellAndVisible(PlayerCell);
	// A free camera (ac.Cine.Free) can fly past the player's visible set; the camera's own last cell and its
	// visible set follow it from frame to frame.
	AddCellAndVisible(LastViewerCell);
	for (const uint32 Block : Blocks)
	{
		for (const FOriginalViewEntrance& Entrance : FindEntrances(Block))
		{
			if (FVector::DistSquared(CameraMeters, OriginalViewBlockOrigin(Block) + OriginalViewDatVector(Entrance.Frame.Origin))
				<= FMath::Square(64.0))
			{
				Candidates.AddUnique(Entrance.Cell);
				for (const uint16 Neighbor : Entrance.Candidates)
				{
					Candidates.AddUnique((Entrance.Cell & 0xffff0000u) | Neighbor);
				}
			}
		}
	}
	for (const uint32 Candidate : Candidates)
	{
		if (IsPointInCell(Candidate, CameraMeters))
		{
			return Candidate;
		}
	}
	// A camera placed (or cut) away from both sets, as a cinematic shot starts: every cell of the player's
	// landblock. A block's cells are numbered from 0x0100 without gaps.
	if ((PlayerCell & 0xffffu) >= 0x100u)
	{
		for (uint32 CellId = (PlayerCell & 0xffff0000u) | 0x100u; (CellId & 0xffffu) < 0xfffeu && FindCell(CellId); ++CellId)
		{
			if (!Candidates.Contains(CellId) && IsPointInCell(CellId, CameraMeters))
			{
				return CellId;
			}
		}
	}
	return 0;
}

bool AcOriginalView::FIndoor::FSource::IsPointInCell(uint32 CellId, const FVector& PointMeters)
{
	const FDatEnvCell* Cell = FindCell(CellId);
	const FDatCellStruct* Shape = Cell ? FindShape(*Cell) : nullptr;
	if (!Shape)
	{
		return false;
	}
	const FVector Point = OriginalViewDatTransform(Cell->Position, CellId >> 16).InverseTransformPosition(PointMeters);
	return AcCore::DoesDatCellContainPoint(*Shape, {static_cast<float>(Point.X), static_cast<float>(Point.Y), static_cast<float>(Point.Z)});
}

FOriginalViewOpening AcOriginalView::FIndoor::FSource::CellOpening(const FDatEnvCell& Cell, uint16 PolygonId,
	const FVector& CameraMeters)
{
	if (const FDatCellStruct* Shape = FindShape(Cell))
	{
		const TArray<FDatVector> Vertices = OriginalViewPortalVertices(Shape->Vertices, Shape->Polygons, PolygonId);
		return OriginalViewOpening(Vertices, Cell.Position, Cell.Id, CameraMeters);
	}
	return {};
}

void AcOriginalView::FIndoor::FSource::VisitOpenings(const FDatEnvCell& Cell, const FOriginalViewPortalVisit& Visit,
	const TSet<uint32>& Available, const FVector& CameraMeters, const FMatrix44f& ViewProjection,
	TArray<FOriginalViewPortalVisit>& Pending, FRoomViews& OutViews, bool bCollectLandscape)
{
	for (size_t Index = 0; Index < Cell.Portals.size(); ++Index)
	{
		if (static_cast<int32>(Index) == Visit.Reciprocal)
		{
			continue;
		}
		const AcCore::FDatCellPortal& Portal = Cell.Portals[Index];
		const bool bLandscape = (Portal.Flags & 4u) != 0;
		const uint32 Destination = (Cell.Id & 0xffff0000u) | Portal.OtherCellId;
		if ((bLandscape && !bCollectLandscape) || (!bLandscape && !Available.Contains(Destination)))
		{
			continue;
		}
		const FOriginalViewOpening Opening = CellOpening(Cell, Portal.PolygonId, CameraMeters);
		if (!IsPortalFacingCamera(Portal.Flags, Opening.CameraPlaneMeters, true))
		{
			continue;
		}
		FPortalWindow Window = IntersectPortalWindows(ProjectPortalWindow(Opening.Points, ViewProjection), Visit.Window);
		if (Window.IsEmpty())
		{
			continue;
		}
		if (bLandscape)
		{
			AddOriginalViewWindow(OutViews.Landscape, Window);
			continue;
		}
		const FDatEnvCell* Neighbor = FindCell(Destination);
		if (!Neighbor)
		{
			continue;
		}
		if ((Portal.Flags & 1u) == 0 && Portal.OtherPortalId >= 0 &&
			static_cast<size_t>(Portal.OtherPortalId) < Neighbor->Portals.size())
		{
			const FOriginalViewOpening Other = CellOpening(*Neighbor, Neighbor->Portals[Portal.OtherPortalId].PolygonId, CameraMeters);
			Window = IntersectPortalWindows(MoveTemp(Window), ProjectPortalWindow(Other.Points, ViewProjection));
		}
		if (!Window.IsEmpty())
		{
			Pending.Add({Destination, Portal.OtherPortalId, Opening.DistanceSquared, MoveTemp(Window)});
		}
	}
}

void AcOriginalView::FIndoor::FSource::Walk(FOriginalViewPortalVisit Root, TConstArrayView<uint16> Candidates,
	const FVector& CameraMeters, const FMatrix44f& ViewProjection, FRoomViews& OutViews,
	bool bCollectLandscape, bool bFromLandscape)
{
	TSet<uint32> Available;
	Available.Add(Root.Cell);
	for (const uint16 Candidate : Candidates)
	{
		Available.Add((Root.Cell & 0xffff0000u) | Candidate);
	}
	TMap<uint32, TArray<FPortalWindow>> Reached;
	TArray<FOriginalViewPortalVisit> Pending;
	Pending.Add(MoveTemp(Root));
	while (!Pending.IsEmpty())
	{
		int32 Nearest = 0;
		for (int32 Index = 1; Index < Pending.Num(); ++Index)
		{
			if (Pending[Index].DistanceSquared < Pending[Nearest].DistanceSquared)
			{
				Nearest = Index;
			}
		}
		FOriginalViewPortalVisit Visit = MoveTemp(Pending[Nearest]);
		Pending.RemoveAt(Nearest, EAllowShrinking::No);
		const FDatEnvCell* Cell = FindCell(Visit.Cell);
		if (!Cell || !AddOriginalViewWindow(Reached.FindOrAdd(Visit.Cell), Visit.Window))
		{
			continue;
		}
		FVisibleRoom* Room = OutViews.Rooms.FindByPredicate([&Visit](const FVisibleRoom& Existing)
		{
			return Existing.CellId == Visit.Cell;
		});
		if (!Room)
		{
			Room = &OutViews.Rooms.AddDefaulted_GetRef();
			Room->CellId = Visit.Cell;
			Room->bFromLandscape = bFromLandscape;
		}
		AddOriginalViewWindow(Room->Windows, Visit.Window);
		VisitOpenings(*Cell, Visit, Available, CameraMeters, ViewProjection, Pending, OutViews, bCollectLandscape);
	}
}

void AcOriginalView::FIndoor::FSource::SeedFromBuildings(TConstArrayView<uint32> Blocks,
	TConstArrayView<FPortalWindow> Apertures, const FVector& CameraMeters,
	const FMatrix44f& ViewProjection, FRoomViews& OutViews)
{
	for (const uint32 Block : Blocks)
	{
		for (const FOriginalViewEntrance& Entrance : FindEntrances(Block))
		{
			if (Entrance.Cell == OutViews.ViewerCell)
			{
				continue;
			}
			const FOriginalViewOpening Opening = OriginalViewOpening(Entrance.Vertices, Entrance.Frame, Entrance.Cell, CameraMeters);
			if (!IsPortalFacingCamera(Entrance.Flags, Opening.CameraPlaneMeters, false))
			{
				continue;
			}
			FPortalWindow Projected = ProjectPortalWindow(Opening.Points, ViewProjection);
			if (Projected.IsEmpty())
			{
				continue;
			}
			if (Apertures.IsEmpty())
			{
				Walk({Entrance.Cell, Entrance.Reciprocal, Opening.DistanceSquared, MoveTemp(Projected)},
					Entrance.Candidates, CameraMeters, ViewProjection, OutViews, false, true);
				continue;
			}
			// Match retail PView::DrawPortal (DAT_008ee3d0): clip each building entrance against
			// the outdoor landscape window(s) and walk its interior without re-opening landscape.
			TArray<FPortalWindow> Clipped;
			Clipped.Reserve(Apertures.Num());
			for (const FPortalWindow& Aperture : Apertures)
			{
				AddOriginalViewWindow(Clipped, IntersectPortalWindows(Projected, Aperture));
			}
			for (FPortalWindow& Window : Clipped)
			{
				Walk({Entrance.Cell, Entrance.Reciprocal, Opening.DistanceSquared, MoveTemp(Window)},
					Entrance.Candidates, CameraMeters, ViewProjection, OutViews, false, true);
			}
		}
	}
}

bool AcOriginalView::FIndoor::FSource::Build(uint32 PlayerCell, uint32 ViewerCell, const FVector& AbsoluteCamera,
	const FMatrix44f& ViewProjection, FRoomViews& OutViews)
{
	const FVector CameraMeters = OriginalViewAbsoluteMeters(AbsoluteCamera);
	const int32 CenterX = FMath::FloorToInt(CameraMeters.X / AcUtil::AcLandblockMeters);
	const int32 CenterY = FMath::FloorToInt(CameraMeters.Y / AcUtil::AcLandblockMeters);
	const uint32 CameraBlock = (FMath::Clamp(CenterX, 0, 254) << 8) | FMath::Clamp(CenterY, 0, 254);
	bool bRefreshCache = CacheBlock != CameraBlock;
#if WITH_DEV_AUTOMATION_TESTS
	bRefreshCache = bRefreshCache && !bUseTestFixture;
#endif
	if (bRefreshCache)
	{
		CacheBlock = CameraBlock;
		Cells.Reset();
		Shapes.Reset();
		Entrances.Reset();
	}
#if WITH_DEV_AUTOMATION_TESTS
	if (!bUseTestFixture)
#endif
	if (DatSource.bNative && AcCore::GetDatOverlayGeneration(AcCore::EDatOverlayFile::Cell) != OverlayGeneration)
	{
		const AcCore::FDatOverlayChanges Changes =
			AcCore::CollectDatOverlayChanges(AcCore::EDatOverlayFile::Cell, OverlayGeneration);
		OverlayGeneration = Changes.Generation;
		if (Changes.bReset)
		{
			Cells.Reset();
			Entrances.Reset();
		}
		for (uint32 Id : Changes.Ids)
		{
			Cells.Remove(Id);
			if ((Id & 0xFFFFu) == 0xFFFEu)
			{
				Entrances.Remove(Id >> 16);
			}
		}
	}
	TArray<uint32, TInlineAllocator<9>> NearbyBlocks;
	TArray<uint32, TInlineAllocator<25>> LandscapeBlocks;
	for (int32 X = FMath::Max(0, CenterX - LandscapeBlockRadius);
		X <= FMath::Min(254, CenterX + LandscapeBlockRadius); ++X)
	{
		for (int32 Y = FMath::Max(0, CenterY - LandscapeBlockRadius);
			Y <= FMath::Min(254, CenterY + LandscapeBlockRadius); ++Y)
		{
			const uint32 Block = static_cast<uint32>((X << 8) | Y);
			LandscapeBlocks.Add(Block);
			if (FMath::Abs(X - CenterX) <= 1 && FMath::Abs(Y - CenterY) <= 1)
			{
				NearbyBlocks.Add(Block);
			}
		}
	}
	const uint32 RealizedCell = ViewerCell ? ViewerCell : FindViewer(PlayerCell, NearbyBlocks, CameraMeters);
	LastViewerCell = RealizedCell;
	if ((RealizedCell & 0xffffu) >= 0x100u)
	{
		const FDatEnvCell* Viewer = FindCell(RealizedCell);
		if (!Viewer)
		{
			return false;
		}
		OutViews.ViewerCell = RealizedCell;
		const TConstArrayView<uint16> Candidates(Viewer->VisibleCells.data(), static_cast<int32>(Viewer->VisibleCells.size()));
		Walk({Viewer->Id, INDEX_NONE, 0.0, MakeFullWindow()}, Candidates, CameraMeters, ViewProjection, OutViews, true, false);
		if (!OutViews.Landscape.IsEmpty())
		{
			SeedFromBuildings(LandscapeBlocks, OutViews.Landscape, CameraMeters, ViewProjection, OutViews);
		}
		return !OutViews.Rooms.IsEmpty();
	}
	SeedFromBuildings(LandscapeBlocks, {}, CameraMeters, ViewProjection, OutViews);
	return true;
}

#if WITH_DEV_AUTOMATION_TESTS
void AcOriginalView::FIndoor::FSource::SetTestFixture(TArray<FDatEnvCell>&& TestCells,
	TArray<AcCore::FDatEnvironment>&& TestShapes, TConstArrayView<FTestBuildingEntrance> TestEntrances)
{
	bUseTestFixture = true;
	Cells.Reset();
	Shapes.Reset();
	Entrances.Reset();
	for (FDatEnvCell& Cell : TestCells)
	{
		const uint32 Id = Cell.Id;
		Cells.Add(Id, MakeUnique<FDatEnvCell>(MoveTemp(Cell)));
	}
	for (AcCore::FDatEnvironment& Shape : TestShapes)
	{
		const uint32 Id = Shape.Id;
		Shapes.Add(Id, MakeUnique<AcCore::FDatEnvironment>(MoveTemp(Shape)));
	}
	for (const FTestBuildingEntrance& Input : TestEntrances)
	{
		FOriginalViewEntrance& Entrance = Entrances.FindOrAdd(Input.Block).AddDefaulted_GetRef();
		Entrance.Cell = Input.Cell;
		Entrance.Reciprocal = Input.Reciprocal;
		Entrance.Frame.Origin = {static_cast<float>(Input.OriginMeters.X),
			static_cast<float>(Input.OriginMeters.Y), static_cast<float>(Input.OriginMeters.Z)};
		Entrance.Frame.W = static_cast<float>(Input.Rotation.W);
		Entrance.Frame.X = static_cast<float>(Input.Rotation.X);
		Entrance.Frame.Y = static_cast<float>(Input.Rotation.Y);
		Entrance.Frame.Z = static_cast<float>(Input.Rotation.Z);
		Entrance.Flags = Input.Flags;
		Entrance.Candidates = Input.Candidates;
		for (const FVector& Point : Input.VerticesMeters)
		{
			Entrance.Vertices.Add({static_cast<float>(Point.X), static_cast<float>(Point.Y), static_cast<float>(Point.Z)});
		}
	}
}

void AcOriginalView::FIndoor::SetTestFixture(TArray<FDatEnvCell>&& TestCells,
	TArray<AcCore::FDatEnvironment>&& TestShapes, TConstArrayView<FTestBuildingEntrance> TestEntrances)
{
	Source->SetTestFixture(MoveTemp(TestCells), MoveTemp(TestShapes), TestEntrances);
}
#endif

AcOriginalView::FIndoor::FIndoor(const FDatSource& DatSource)
	: Source(MakeUnique<FSource>(DatSource))
{
}
AcOriginalView::FIndoor::~FIndoor() = default;

void AcOriginalView::FIndoor::Prewarm()
{
	Source->Open();
}

bool AcOriginalView::FIndoor::BuildViews(uint32 PlayerCell, uint32 ViewerCell, const FVector& AbsoluteCamera,
	const FMatrix44f& ViewProjection, FRoomViews& OutViews)
{
	OutViews = {};
	const FSource::EOpenState State = Source->Open();
	if (State != FSource::EOpenState::Ready)
	{
		return State == FSource::EOpenState::Unavailable && (PlayerCell & 0xffffu) < 0x100u;
	}
	return Source->Build(PlayerCell, ViewerCell, AbsoluteCamera, ViewProjection, OutViews);
}

void AcOriginalView::WaitForIndoorDatReleases()
{
	FIndoorDatReleasePool& Pool = IndoorDatReleasePool();
	TArray<UE::Tasks::FTask> Pending;
	{
		FScopeLock Lock(&Pool.Mutex);
		Pool.bClosed = true;
		Pending = MoveTemp(Pool.Releases);
	}
	UE::Tasks::Wait(Pending);
}
