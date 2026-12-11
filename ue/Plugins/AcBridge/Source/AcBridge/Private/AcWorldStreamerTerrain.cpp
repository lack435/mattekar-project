// ============================================================================
// Terrain streaming: world/control/cut blobs, runtime heightmesh generation,
// imported terrain fallback, and visual-conformance debug commands.
// ============================================================================

#include "AcWorldStreamer.h"
#include "AcBakedTerrainReader.h"
#include "AcRegionalScenery.h"
#include "AcTerrainControlPadding.h"
#include "AcWorldStreamerHelpers.h"
#include "AcWorldStreamerWaterFlow.h"
#include "AcVolcanicLavaSubdivision.h"
#include "AcWorldStreamerVolcanicClutter.h"
#include "AcGroundWindow.h"
#include "AcWorldStreamerGroundMaterials.h"
#include "AcBridgeSubsystem.h"
#include "AcAssetLibrary.h"
#include "AcTerrainGroundCoverage.h"
#include "Util/AcFrameMath.h"
#include "Util/AcManifest.h"
#include "Util/AcSurfaceMath.h"
#include "Util/AcTerrainMath.h"
#include "Util/AcMeshCollision.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "GameFramework/PlayerController.h"
#include "AcWorldStreamerTerrainMeshRep.h"
#include "HAL/PlatformFileManager.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/App.h"
#include "Misc/Compression.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

#include "AcBridgeLog.h"

using AcUtil::AcToUe;             // AC meters -> UE centimeters (Util/AcFrameMath.h)
using AcUtil::AcLandblockMeters;  // a landblock is 8x8 cells of 24m
using AcWorldStreamerPrivate::MakeControlTexture;
using AcWorldStreamerGround::ApplyCornerGroundParameters;

// Parse datpipe's full-world terrain blobs (ADR 0003) from Content/AcAssets. terrain_world.bin (heights
// + per-vertex types, ~16 MB) is held in full; terrain_control.bin (per-landblock idx/wt, can be GBs) is
// only opened -- its header read for the resolution -- and read per landblock on stream-in. Both are
// byte-packed/little-endian, parsed field-by-field (never memcpy a struct -- see TerrainWorld.cs).
void UAcWorldStreamer::LoadTerrainWorld()
{
	BakedTerrain->LoadTerrainWorld(*this);
	AcWorldStreamerVolcanic::BuildVolcanicGroundEnvelopes(
		WorldTerrain, WorldVertexDim, WorldCellSizeM, VolcanicGroundEnvelopes);
	UE_LOG(LogAcWorldStream, Log, TEXT("volcanic ground envelopes: %d landblocks"),
		VolcanicGroundEnvelopes.Num());
	AcWorldStreamerWaterFlow::BuildRiverFlowField(
		WorldTerrain, WorldHeightTable, WorldVertexDim, RiverFlowField);
	UE_LOG(LogAcWorldStream, Log, TEXT("river flow field: %d running-water vertices"),
		RiverFlowField.Num());
}

const FAcVolcanicGroundEnvelope* UAcWorldStreamer::FindVolcanicGroundEnvelope(uint32 LandblockWord) const
{
	return VolcanicGroundEnvelopes.Find(LandblockWord);
}

bool UAcWorldStreamer::SampleTerrainType(uint32 LandblockWord, const FVector& AcLocalOrigin, uint8& OutType) const
{
	uint16 TerrainWord = 0;
	if (!SampleTerrainWord(LandblockWord, AcLocalOrigin, TerrainWord))
	{
		return false;
	}
	OutType = static_cast<uint8>((TerrainWord >> 2) & 0x1f);
	return true;
}

bool UAcWorldStreamer::SampleTerrainWord(
	uint32 LandblockWord, const FVector& AcLocalOrigin, uint16& OutWord) const
{
	const FAcLandblockTerrain* T = FindRenderTerrain(LandblockWord);
	const int32 Dimension = WorldVertexDim > 1 ? WorldVertexDim : 9;
	const float CellSize = WorldCellSizeM > 0.0f ? WorldCellSizeM : 24.0f;
	if (!T || T->Terrain.Num() != Dimension * Dimension)
	{
		return false;
	}
	const int32 X = FMath::Clamp(FMath::RoundToInt(AcLocalOrigin.X / CellSize), 0, Dimension - 1);
	const int32 Y = FMath::Clamp(FMath::RoundToInt(AcLocalOrigin.Y / CellSize), 0, Dimension - 1);
	OutWord = T->Terrain[X * Dimension + Y];
	return true;
}

// --- Terrain geometry source for the meshrep precompute walker (issue #1182) ---
// The walker runs in a commandlet with no bridge subsystem and no world; it needs only the two
// blobs the geometry build reads. Everything else Initialize does (manifests, delegates, water,
// the mesh-rep queues) stays untouched, and Shutdown closes exactly what this opened.
bool UAcWorldStreamer::InitializeTerrainGeometrySource()
{
	LoadTerrainWorld();
	LoadTerrainCutMask();
	if (WorldTerrain.Num() == 0 || WorldVertexDim <= 1 || WorldHeightTable.Num() == 0)
	{
		return false;
	}
	// The cells each block's field carves out (#4021), loaded as the runtime loads them (the
	// packed blob, else the JSON manifest) so the walker's keys match the runtime's.
	LoadEnvCellManifest();
	// The streamer tolerates a blob that ends mid-record (it streams what loaded); a shipped
	// cache authored from one would silently lack landblocks, so the walker requires every
	// declared record.
	if (WorldTerrain.Num() != WorldTerrainDeclaredCount)
	{
		UE_LOG(LogAcWorldStream, Error,
			TEXT("terrain_world.bin declares %d landblocks but %d loaded; refusing to precompute from a truncated blob"),
			WorldTerrainDeclaredCount, WorldTerrain.Num());
		return false;
	}
	return true;
}

void UAcWorldStreamer::ShutdownTerrainGeometrySource()
{
	BakedTerrain->ResetGeometrySource();
	EnvCellsBin = FAcPlacementBin();
	EnvCellsByCell.Empty();
	TerrainGroundCache.Empty();
	TerrainGroundCacheOrder.Empty();
	WorldTerrain.Empty();
	WorldHeightTable.Empty();
	WorldTerrainDeclaredCount = 0;
	WorldVertexDim = 0;
	WorldCellSizeM = 0.0f;
}

void UAcWorldStreamer::GetTerrainLandblockWords(TArray<uint32>& OutWords) const
{
	WorldTerrain.GetKeys(OutWords);
	OutWords.Sort();
}

// Load the terrain-cutout index (landblock_terrain_cut.bin, ACTX v5; datpipe PlacementBin.cs). Only the
// offset table is read here (word -> zlib block offset + length); each building block's clipped grass
// triangles are streamed + inflated on terrain spawn (SpawnTerrainGenerated), so it costs no resident RAM.
// The file handle stays open for the per-spawn seeks. Absent blob is normal (buildings then render on full
// terrain, the pre-cutout behaviour) -- log and continue.
void UAcWorldStreamer::LoadTerrainCutMask()
{
	BakedTerrain->LoadTerrainCutMask();
}

// Read one landblock's control planes out of terrain_control.bin (any blob version), expanding v3
// uniform records to full constant planes so callers can treat every block identically.
bool UAcWorldStreamer::ReadControlPlanes(uint32 Word, TArray<uint8>& IdxPlane, TArray<uint8>& WtPlane)
{
	return BakedTerrain->ReadControlPlanes(Word, IdxPlane, WtPlane);
}

bool UAcWorldStreamer::ReadTerrainControlPlanesForBiomeProof(
	uint32 LandblockWord, int32& OutResolution,
	TArray<uint8>& OutIndexPlane, TArray<uint8>& OutWeightPlane)
{
	OutResolution = 0;
	if (!ReadControlPlanes(LandblockWord, OutIndexPlane, OutWeightPlane))
	{
		return false;
	}
	OutResolution = BakedTerrain->GetControlResolution();
	return OutResolution > 0;
}

// One landblock's terrain geometry exactly as SpawnTerrainGenerated renders it (and as
// KickTerrainMeshRepresentation hashes it): the 9x9 heightmesh grid in the C=(x,-y,z)*100 frame
// with AC's per-cell diagonal split, seamless cross-block normals, the puddle/runoff vertex
// colors, and -- for a surface-building block -- datpipe's clipped grass triangles in place of the
// full grid. Pure with respect to the world: no actor, no RHI, so the meshrep precompute walker
// (issue #1182) can build the same bytes in a commandlet. Seeks the shared cut-file handle
// (game thread only).
bool UAcWorldStreamer::BuildTerrainLandblockGeometry(uint32 LandblockWord,
	AcTerrainMeshRep::FTerrainLandblockGeometry& OutGeometry)
{
	const FAcLandblockTerrain* T = FindRenderTerrain(LandblockWord);
	const bool bDat = UsesDatOutdoorTerrain(LandblockWord);
	if (!T || (!bDat && (WorldVertexDim <= 1 || WorldHeightTable.IsEmpty())))
	{
		return false;
	}
	const int32 VD = bDat ? 9 : WorldVertexDim, CD = VD - 1;
	const float CS = (bDat ? 24.0f : WorldCellSizeM) * AcToUe;
	const int32 LbX = (LandblockWord >> 8) & 0xFF, LbY = LandblockWord & 0xFF;

	// Vertices in the actor-local C frame (x east, -y so north is +world-Y once the actor origin negates
	// the block Y); Z from the height table. Matches Exporter.BuildLandblock's (x,y,table[h]) under C.
	TArray<FVector> Pos; Pos.SetNumUninitialized(VD * VD);
	TArray<FVector2D> UV; UV.SetNumUninitialized(VD * VD);
	for (int32 X = 0; X < VD; ++X)
	{
		for (int32 Y = 0; Y < VD; ++Y)
		{
			const float Z = RenderTerrainHeight(LandblockWord, X, Y, *T);
			Pos[X * VD + Y] = FVector(X * CS, -Y * CS, Z);
			UV[X * VD + Y] = FVector2D(static_cast<float>(X) / CD, static_cast<float>(Y) / CD);
		}
	}
	// Per-vertex normals by central difference, forced +Z up (two-sided material + explicit up-normals =
	// lit from above regardless of winding). SEAMLESS across landblocks: at the edges we sample the
	// neighbour block's heights so a shared edge vertex computes the SAME normal in both blocks (no
	// lighting crease at boundaries). Adjacent blocks share an edge row, so this block's grid coord -1
	// is the west block's vertex VD-2, and coord VD is the east block's vertex 1. Matches datpipe's
	// HeightmeshNormals. World edge (no neighbour) falls back to a one-sided difference.
	auto HeightZ = [&](int32 GX, int32 GY) -> float
	{
		int32 BX, BY, VX, VY;
		AcTerrainMath::AcNeighborVertex(LbX, LbY, GX, GY, VD, BX, BY, VX, VY);
		uint32 Word = LandblockWord;
		const FAcLandblockTerrain* NT = (BX == LbX && BY == LbY) ? T : nullptr;
		if (NT == nullptr && BX >= 0 && BX <= 0xFF && BY >= 0 && BY <= 0xFF)
		{
			Word = (static_cast<uint32>(BX) << 8) | static_cast<uint32>(BY);
			NT = FindRenderTerrain(Word);
		}
		if (!NT)
		{
			VX = FMath::Clamp(GX, 0, CD);
			VY = FMath::Clamp(GY, 0, CD);
			Word = LandblockWord;
			NT = T;
		}
		return RenderTerrainHeight(Word, VX, VY, *NT);
	};
	auto PosAt = [&](int32 GX, int32 GY) { return FVector(GX * CS, -GY * CS, HeightZ(GX, GY)); };
	TArray<FVector> Nrm; Nrm.SetNumUninitialized(VD * VD);
	for (int32 X = 0; X < VD; ++X)
	{
		for (int32 Y = 0; Y < VD; ++Y)
		{
			const FVector dX = PosAt(X + 1, Y) - PosAt(X - 1, Y);
			const FVector dY = PosAt(X, Y + 1) - PosAt(X, Y - 1);
			FVector Nv = FVector::CrossProduct(dX, dY).GetSafeNormal();
			if (Nv.Z < 0.f) { Nv = -Nv; }
			Nrm[X * VD + Y] = Nv.IsNearlyZero() ? FVector::UpVector : Nv;
		}
	}
	// Puddle slope response in vertex color G. Each grid vertex uses an absolute one-sided relief
	// gradient over its two-cell neighborhood. It matches central differences on a monotonic plane,
	// cannot cancel on alternating ridges, and is shared directly by every adjoining face.
	auto PuddleVertexGate = [&](int32 GridX, int32 GridY)
	{
		return AcTerrainMath::AcPuddleSlopeGate(AcTerrainMath::AcVertexReliefUp(
			CS, HeightZ(GridX, GridY),
			HeightZ(GridX - 1, GridY), HeightZ(GridX + 1, GridY),
			HeightZ(GridX, GridY - 1), HeightZ(GridX, GridY + 1)));
	};
	// Runtime-generated terrain owns a deterministic coarse collection-area signal in vertex color R.
	// Shared mesh vertices receive pooling response in G and downhill response in BA. Both are computed
	// from the same cross-landblock height neighbourhood, so the fixed
	// world-space ribbon bank receives continuous steering weights at every block boundary. This is real
	// height context rather than another texture or slot-name
	// heuristic: shallow local basins receive more pooling potential, while flat ground
	// retains only a small micro-pooling allowance and slopes receive none.
	TArray<FLinearColor> SurfaceColors;
	SurfaceColors.SetNumUninitialized(VD * VD);
	for (int32 X = 0; X < VD; ++X)
	{
		for (int32 Y = 0; Y < VD; ++Y)
		{
			float NeighbourHeightSum = 0.0f;
			int32 NeighbourCount = 0;
			for (int32 Dx = -1; Dx <= 1; ++Dx)
			{
				for (int32 Dy = -1; Dy <= 1; ++Dy)
				{
					if (Dx == 0 && Dy == 0) { continue; }
					NeighbourHeightSum += HeightZ(X + Dx, Y + Dy);
					++NeighbourCount;
				}
			}
			const int32 Index = X * VD + Y;
			const float NeighbourAverage = NeighbourCount > 0
				? NeighbourHeightSum / static_cast<float>(NeighbourCount) : Pos[Index].Z;
			const float Collection = AcSurfaceMath::PuddleCollection(
				Pos[Index].Z, NeighbourAverage);
			const float Center = HeightZ(X, Y);
			const AcTerrainMath::AcFloat2 Runoff = AcTerrainMath::AcVertexRunoffVector(
				CS, Center,
				HeightZ(X - 1, Y), HeightZ(X + 1, Y),
				HeightZ(X, Y - 1), HeightZ(X, Y + 1));
			SurfaceColors[Index] = FLinearColor(
				Collection, PuddleVertexGate(X, Y),
				FMath::Clamp(Runoff.X * 0.5f + 0.5f, 0.0f, 1.0f),
				FMath::Clamp(Runoff.Y * 0.5f + 0.5f, 0.0f, 1.0f));
		}
	}
	// Terrain cutout (ADR 0003): a surface-building block renders datpipe's CLIPPED
	// grass triangles (the 8x8 heightmesh minus the building floor footprint, exact geometric cut) instead
	// of the full heightmesh, so the building floor fills the hole coplanar with no z-fight / seam at any
	// wall angle. Each clip vertex's height/normal/UV is reconstructed here from the block's own heightmesh
	// corners (Pos/Nrm), so it matches the neighbouring un-clipped blocks with no lighting seam. A block
	// with no cut entry renders the full heightmesh (the two-triangle-per-cell path).
	TArray<FVector> MeshPos; TArray<FVector> MeshNrm; TArray<FVector2D> MeshUV;
	TArray<FLinearColor> MeshSurfaceColors; TArray<int32> Tris;
	const bool bHasCut = !UsesDatOutdoors(LandblockWord) && BakedTerrain->HasTerrainCutRecord(LandblockWord);
	bool bClipped = false;
	if (bHasCut)
	{
		TArray<float> Cut;
		if (ReadTerrainCutPlan(LandblockWord, Cut))
		{
			const float* F = Cut.GetData();
			const int32 NumVerts = Cut.Num() / 2; // (x,y) pairs; 3 per triangle
			MeshPos.Reserve(NumVerts); MeshNrm.Reserve(NumVerts); MeshUV.Reserve(NumVerts);
			MeshSurfaceColors.Reserve(NumVerts);
			Tris.Reserve(NumVerts);
			const float InvBlockM = 1.0f / (CD * WorldCellSizeM);      // 1/192
			for (int32 vi = 0; vi < NumVerts; ++vi)
			{
				// A clipped output triangle comes from one source heightmesh cell. Use its
				// centroid to select that cell once for all three corners; exact split interpolation
				// is continuous on cell edges and the diagonal.
				const int32 TriangleStart = (vi / 3) * 3;
				const float CenterGx = (F[TriangleStart * 2] +
					F[(TriangleStart + 1) * 2] + F[(TriangleStart + 2) * 2]) /
					(3.0f * WorldCellSizeM);
				const float CenterGy = (F[TriangleStart * 2 + 1] +
					F[(TriangleStart + 1) * 2 + 1] + F[(TriangleStart + 2) * 2 + 1]) /
					(3.0f * WorldCellSizeM);
				const int32 cx = FMath::Clamp(static_cast<int32>(CenterGx), 0, CD - 1);
				const int32 cy = FMath::Clamp(static_cast<int32>(CenterGy), 0, CD - 1);
				const bool bSplit = AcTerrainMath::AcSplitDir(LbX, LbY, cx, cy);

				// Reconstruct one clip vertex (landblock-local metres mx,my) on the source
				// triangle: exact height and face-local feather, bilinear lighting normal, UV.
				const float mx = F[vi * 2], my = F[vi * 2 + 1];
				const float gx = mx / WorldCellSizeM, gy = my / WorldCellSizeM; // grid coords 0..CD
				const float u = gx - cx, v = gy - cy;
				const int32 LL = cx * VD + cy, LR = (cx + 1) * VD + cy;
				const int32 TL = cx * VD + (cy + 1), TR = (cx + 1) * VD + (cy + 1);
				const float Z = AcTerrainMath::AcTriangleInterpolate(bSplit, u, v,
					Pos[LL].Z, Pos[LR].Z, Pos[TL].Z, Pos[TR].Z);
				MeshPos.Add(FVector(mx * AcToUe, -my * AcToUe, Z));
				const FVector Nv = Nrm[LL] * ((1 - u) * (1 - v)) + Nrm[LR] * (u * (1 - v))
				                 + Nrm[TL] * ((1 - u) * v) + Nrm[TR] * (u * v);
				MeshNrm.Add(Nv.GetSafeNormal());
				MeshUV.Add(FVector2D(mx * InvBlockM, my * InvBlockM));
				FLinearColor Collection = SurfaceColors[LL] * ((1 - u) * (1 - v)) +
					SurfaceColors[LR] * (u * (1 - v)) +
					SurfaceColors[TL] * ((1 - u) * v) + SurfaceColors[TR] * (u * v);
				Collection.G = AcTerrainMath::AcTriangleInterpolate(bSplit, u, v,
					SurfaceColors[LL].G, SurfaceColors[LR].G,
					SurfaceColors[TL].G, SurfaceColors[TR].G);
				Collection.B = AcTerrainMath::AcTriangleInterpolate(bSplit, u, v,
					SurfaceColors[LL].B, SurfaceColors[LR].B,
					SurfaceColors[TL].B, SurfaceColors[TR].B);
				Collection.A = AcTerrainMath::AcTriangleInterpolate(bSplit, u, v,
					SurfaceColors[LL].A, SurfaceColors[LR].A,
					SurfaceColors[TL].A, SurfaceColors[TR].A);
				MeshSurfaceColors.Add(Collection);
				Tris.Add(vi);
			}
			bClipped = MeshPos.Num() >= 3;
		}
		if (!bClipped)
		{
			UE_LOG(LogAcWorldStream, Warning, TEXT("terrain cut 0x%04X read/inflate failed; rendering full terrain"), LandblockWord);
			MeshPos.Reset(); MeshNrm.Reset(); MeshUV.Reset(); MeshSurfaceColors.Reset(); Tris.Reset();
		}
	}

	if (!bClipped)
	{
		Tris.Reserve(CD * CD * 6);
		for (int32 X = 0; X < CD; ++X)
		{
			for (int32 Y = 0; Y < CD; ++Y)
			{
				const int32 LL = X * VD + Y, LR = (X + 1) * VD + Y;
				const int32 TL = X * VD + (Y + 1), TR = (X + 1) * VD + (Y + 1);
				int Cell[6];
				AcTerrainMath::AcCellTriangles(
					AcTerrainMath::AcSplitDir(LbX, LbY, X, Y), LL, LR, TL, TR, Cell);
				Tris.Append({ Cell[0], Cell[1], Cell[2], Cell[3], Cell[4], Cell[5] });
			}
		}
	}

	OutGeometry.bClipped = bClipped;
	OutGeometry.Positions = bClipped ? MeshPos : Pos;
	OutGeometry.Normals = bClipped ? MeshNrm : Nrm;
	OutGeometry.UVs = bClipped ? MeshUV : UV;
	OutGeometry.Colors = bClipped ? MeshSurfaceColors : SurfaceColors;
	OutGeometry.Triangles = MoveTemp(Tris);
	OutGeometry.GridPositions = MoveTemp(Pos);
	OutGeometry.GridNormals = MoveTemp(Nrm);
	return true;
}

bool UAcWorldStreamer::ReadTerrainCutPlan(uint32 LandblockWord, TArray<float>& OutMetres)
{
	return !UsesDatOutdoors(LandblockWord) && BakedTerrain->ReadTerrainCutPlan(LandblockWord, OutMetres);
}

TSharedPtr<const FAcTerrainGroundCoverage> UAcWorldStreamer::FindTerrainGround(uint32 LandblockWord)
{
	if (UsesDatOutdoors(LandblockWord))
	{
		return nullptr;
	}
	// Neighbouring blocks share their cuts, so each is decoded once and kept in a small bounded cache.
	if (const TSharedPtr<const FAcTerrainGroundCoverage>* Cached = TerrainGroundCache.Find(LandblockWord))
	{
		TerrainGroundCacheOrder.Remove(LandblockWord);
		TerrainGroundCacheOrder.Add(LandblockWord);
		return *Cached;
	}
	// Only the plan is needed, so the cut is read straight from the blob rather than rebuilding the
	// block's render geometry.
	TArray<float> Cut;
	if (!ReadTerrainCutPlan(LandblockWord, Cut))
	{
		return nullptr;
	}
	TArray<FVector2D> Triangles;
	Triangles.Reserve(Cut.Num() / 2);
	for (int32 Index = 0; Index + 1 < Cut.Num(); Index += 2)
	{
		Triangles.Emplace(Cut[Index] * AcToUe, Cut[Index + 1] * AcToUe);
	}
	TSharedPtr<const FAcTerrainGroundCoverage> Ground = MakeShared<const FAcTerrainGroundCoverage>(Triangles);
	TerrainGroundCache.Add(LandblockWord, Ground);
	TerrainGroundCacheOrder.Add(LandblockWord);
	if (TerrainGroundCacheOrder.Num() > TerrainGroundCacheEntries)
	{
		TerrainGroundCache.Remove(TerrainGroundCacheOrder[0]);
		TerrainGroundCacheOrder.RemoveAt(0);
	}
	return Ground;
}

bool UAcWorldStreamer::BuildTerrainRepresentationGeometry(uint32 LandblockWord,
	TArray<FVector3f>& OutPositions, TArray<uint32>& OutIndices,
	TArray<AcTerrainMeshRep::FTerrainCarveCell>& OutCarveCells)
{
	AcTerrainMeshRep::FTerrainLandblockGeometry Geometry;
	if (!BuildTerrainLandblockGeometry(LandblockWord, Geometry))
	{
		return false;
	}
	AcTerrainMeshRep::CopyRepresentationGeometry(Geometry, OutPositions, OutIndices);
	return GatherTerrainCarveCells(LandblockWord, OutCarveCells);
}

bool UAcWorldStreamer::GatherTerrainCarveCells(uint32 LandblockWord,
	TArray<AcTerrainMeshRep::FTerrainCarveCell>& OutCells) const
{
	OutCells.Reset();
	// Cell index order, so the carve boxes (part of the cache key) are the same every visit.
	TArray<TPair<uint16, AcTerrainMeshRep::FTerrainCarveCell>> Ordered;
	auto Add = [&Ordered](uint16 Index, const FAcEnvCell& Cell)
	{
		// The cell's frame in the terrain mesh's: C = (x,-y,z) * 100 from the landblock origin, as
		// the streamer places the cell itself.
		AcTerrainMeshRep::FTerrainCarveCell Carve;
		Carve.ShapeKey = Cell.ShapeKey;
		Carve.Placement = FTransform3f(
			FQuat4f(Cell.AcRot.X, -Cell.AcRot.Y, Cell.AcRot.Z, -Cell.AcRot.W),
			FVector3f(Cell.AcPos.X, -Cell.AcPos.Y, Cell.AcPos.Z) * AcToUe);
		Ordered.Emplace(Index, Carve);
	};
	if (EnvCellsBin.IsBacked())
	{
		TArray<TPair<uint16, FAcEnvCell>> Cells;
		uint32 Declared = 0;
		if (!ReadEnvCellBlock(LandblockWord, Cells, Declared))
		{
			return false;
		}
		for (const TPair<uint16, FAcEnvCell>& Cell : Cells) { Add(Cell.Key, Cell.Value); }
	}
	else
	{
		for (const TPair<uint32, FAcEnvCell>& Cell : EnvCellsByCell)
		{
			if ((Cell.Key >> 16) == LandblockWord) { Add(static_cast<uint16>(Cell.Key & 0xFFFF), Cell.Value); }
		}
	}
	Ordered.Sort([](const auto& A, const auto& B) { return A.Key < B.Key; });
	OutCells.Reserve(Ordered.Num());
	for (const TPair<uint16, AcTerrainMeshRep::FTerrainCarveCell>& Cell : Ordered) { OutCells.Add(Cell.Value); }
	return true;
}

// Generate one landblock's terrain actor from the streamed blob: a transient UStaticMesh heightmesh
// (9x9 grid in the C=(x,-y,z)*100 frame, AC's per-cell diagonal split; issue #1015 -- a real static
// mesh so runtime DF/Lumen-card generation can cover terrain) + per-landblock idx/wt control
// textures + a per-landblock M_AcTerrainSplat MID -- parity with the imported-region path, world-wide.
AActor* UAcWorldStreamer::SpawnTerrainGenerated(uint32 LandblockWord)
{
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	const FAcLandblockTerrain* T = FindRenderTerrain(LandblockWord);
	const bool bDat = UsesDatOutdoorTerrain(LandblockWord);
	if (!World || !T || (!bDat && (WorldVertexDim <= 1 || WorldHeightTable.IsEmpty())))
	{
		return nullptr;
	}
	const int32 LbX = (LandblockWord >> 8) & 0xFF, LbY = LandblockWord & 0xFF;

	// Headless runs (-nullrhi smoke test, issue #1145) have no RHI: a transient UStaticMesh built
	// from mesh descriptions would try to initialize render resources, and the control textures,
	// splat MID, snow shell and DF/card representation are all render-side work with no consumer.
	// Spawn a bare transient actor so the streamer's bookkeeping (TerrainActors, stream
	// generations, water lifecycle, bulk ACK) is unchanged, and skip the geometry.
	if (!FApp::CanEverRender())
	{
		const FVector Location = AcUtil::AcWorldToUe(
			FVector(LbX * AcLandblockMeters, LbY * AcLandblockMeters, 0.0f), World);
		FActorSpawnParameters Params; Params.ObjectFlags |= RF_Transient;
		AActor* Actor = World->SpawnActor<AActor>(
			AActor::StaticClass(), FTransform(FQuat::Identity, Location), Params);
		UE_LOG(LogAcWorldStream, Verbose,
			TEXT("generated terrain landblock 0x%04X skipped: headless run (no RHI)"), LandblockWord);
		return Actor;
	}

	// Issue #1015: the landblock is a transient UStaticMesh (fast build, CPU-accessible buffers),
	// not a UProceduralMeshComponent, so the runtime distance-field / Lumen-card generation can
	// cover terrain. Same geometry, same vertex-color signals, same collision profile.
	AcTerrainMeshRep::FTerrainLandblockGeometry Geometry;
	if (!BuildTerrainLandblockGeometry(LandblockWord, Geometry))
	{
		return nullptr;
	}

	// Build control textures before the static mesh so volcanic lava subdivision can read the
	// exact baked control texels (including clipped landblocks and neighbor-blended lava cells).
	const bool bHasSplatControl = !bDat && Assets->SplatMaterial && BakedTerrain->HasReadableControl();
	UTexture2D* IdxTex = nullptr;
	UTexture2D* WtTex = nullptr;
	bool bPadded = false;
	const FAcVolcanicGroundEnvelope* VolcanicEnvelopeForSubdiv = bDat ? nullptr : FindVolcanicGroundEnvelope(LandblockWord);
	const int32 ControlPadding = (bHasSplatControl && VolcanicEnvelopeForSubdiv)
		? FMath::Clamp(FMath::CeilToInt(BakedTerrain->GetControlResolution() * (60.0f / 192.0f)) + 2, 1, BakedTerrain->GetControlResolution())
		: 1;
	TArray<uint8> ThermalIdx;
	TArray<uint8> ThermalWt;
	TArray<uint8> PaddedIdx;
	int32 ThermalControlRes = 0;
	if (bHasSplatControl)
	{
		BuildGeneratedTerrainControlTextures(LandblockWord, LbX, LbY, ControlPadding, IdxTex, WtTex, bPadded,
			ThermalIdx, ThermalWt, ThermalControlRes, VolcanicEnvelopeForSubdiv ? &PaddedIdx : nullptr);
	}

	TArray<FVector> SubPos;
	TArray<FVector> SubNrm;
	TArray<FVector2D> SubUV;
	TArray<FLinearColor> SubCol;
	TArray<int32> SubTris;
	const bool bUsePaddedIdx = bPadded && !PaddedIdx.IsEmpty();
	const bool bSubdividedLava = VolcanicEnvelopeForSubdiv != nullptr &&
		AcVolcanicLavaSubdivision::Build(
			LbX, LbY, WorldVertexDim, T->Terrain,
			bUsePaddedIdx ? PaddedIdx : ThermalIdx, ThermalControlRes,
			bUsePaddedIdx ? ControlPadding : 0,
			BakedTerrain ? BakedTerrain->GetControlBytesPerTexel() : 0,
			Geometry, SubPos, SubNrm, SubUV, SubCol, SubTris);

	FString MeshError;
	UStaticMesh* TerrainMesh = AcTerrainMeshRep::BuildTerrainStaticMesh(
		this,
		bSubdividedLava ? SubPos : Geometry.Positions,
		bSubdividedLava ? SubNrm : Geometry.Normals,
		bSubdividedLava ? SubUV : Geometry.UVs,
		bSubdividedLava ? SubCol : Geometry.Colors,
		bSubdividedLava ? SubTris : Geometry.Triangles,
		Assets ? Assets->GetTerrainRepeatCentimeters() : 0.0f, MeshError,
		bSubdividedLava ? &Geometry : nullptr,
		bSubdividedLava ? 1.65f : 0.0f);
	if (TerrainMesh == nullptr)
	{
		UE_LOG(LogAcWorldStream, Warning, TEXT("terrain landblock 0x%04X static mesh build failed: %s"),
			LandblockWord, *MeshError);
		return nullptr;
	}

	const FVector Location = AcUtil::AcWorldToUe(FVector(LbX * AcLandblockMeters, LbY * AcLandblockMeters, 0.0f), World);
	FActorSpawnParameters Params; Params.ObjectFlags |= RF_Transient;
	AActor* Actor = World->SpawnActor<AActor>(AActor::StaticClass(), FTransform(FQuat::Identity, Location), Params);
	if (Actor == nullptr) { return nullptr; }
	UStaticMeshComponent* TerrainComponent = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(TerrainComponent);
	// SetRootComponent on a fresh NewObject component does NOT adopt the actor's spawn transform -- the
	// new root sits at identity, so without this every landblock stacks at world origin. Apply Location
	// before registration and retain Static mobility: generated terrain is authored world geometry and
	// must participate in movable-light shadow caching just like imported terrain.
	TerrainComponent->SetMobility(EComponentMobility::Static);
	TerrainComponent->SetStaticMesh(TerrainMesh);
	if (bSubdividedLava)
	{
		TerrainComponent->SetBoundsScale(1.15f);
		// Disable WPO past 80 m so distant BasePass and Virtual Shadow Map pages skip vertex
		// displacement before LOD1 (128-tri base terrain) takes over cleanly without popping.
		TerrainComponent->WorldPositionOffsetDisableDistance = 8000;
	}
	// The terrain heightfield is single-sided (M_AcTerrainSplat); without two-sided shadow
	// casting its backfaces are culled from shadow depths and AC's buried authored glow-lights
	// shine up through the ground unoccluded.
	TerrainComponent->bCastShadowAsTwoSided = true;
	// The sun's screen-space contact shadows (AcLightingControllerSetup) are for trim and foliage
	// roots. Traced against coarse terrain seen across a crest, they mark the dip beyond it as
	// occluded: a hard, view-dependent band along a triangle edge. Terrain still receives them, and
	// its real shadows come from the shadow maps.
	TerrainComponent->bCastContactShadow = false;
	Actor->SetActorLocationAndRotation(Location, FQuat::Identity);
	TerrainComponent->RegisterComponent();

	// Camera-only collision (the spherecast can't sink through terrain); QueryOnly + complex trimesh
	// (the mesh's BodySetup is complex-as-simple with CPU-readable index data).
	TerrainComponent->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	TerrainComponent->SetCollisionObjectType(ECC_WorldStatic);
	TerrainComponent->SetCollisionResponseToAllChannels(ECR_Ignore);
	TerrainComponent->SetCollisionResponseToChannel(ECC_Camera, ECR_Block);
	TerrainComponent->SetCollisionResponseToChannel(ECC_GameTraceChannel1, ECR_Block); // WeatherBlocker
	if (bDat)
	{
		ApplyDatTerrainMaterial(*TerrainComponent, LandblockWord);
		return Actor;
	}

	// Kick the background distance-field / Lumen-card build (no-op while the generation cvars are
	// off). Positions/indices are copied out here so the spawn arrays stay game-thread-owned.
	{
		TArray<FVector3f> RepPositions;
		TArray<uint32> RepIndices;
		AcTerrainMeshRep::CopyRepresentationGeometry(Geometry, RepPositions, RepIndices);
		// An unreadable cell block builds the field uncarved, under the key the block had before
		// carving: valid, and replaced by the carved key on a later visit that reads the cells.
		TArray<AcTerrainMeshRep::FTerrainCarveCell> CarveCells;
		if (!GatherTerrainCarveCells(LandblockWord, CarveCells))
		{
			UE_LOG(LogAcWorldStream, Warning,
				TEXT("terrain landblock 0x%04X: its cells did not read; its distance field is built without carving them"),
				LandblockWord);
		}
		KickTerrainMeshRepresentation(LandblockWord, TerrainComponent, TerrainMesh,
			MoveTemp(RepPositions), MoveTemp(RepIndices), MoveTemp(CarveCells));
	}

	// Per-landblock splat MID: reuse M_AcTerrainSplat + the shared type array, but this block's own control
	// textures, mapping world XY -> 0..1 across THIS block (same formula as the region MID with nx=ny=1).
	//
	// CROSS-BLOCK GUTTER: per-block textures clamp their bilinear at the block edge, which chops the
	// wt coverage ramp mid-feather wherever a road/blend crosses a landblock boundary -- roads visibly
	// "miss a chunk" at seams, worst at angled crossings (the region path never had this: it samples
	// one continuous atlas). Each block gets a one-texel border, widened for volcanic snow contact,
	// copied from the 8 neighbors' records (all in the same blob -- no re-export needed); the MID's
	// ControlScale/Offset remap the block to the padded interior, so bilinear (and the 4-tap blur)
	// reads real neighbor data across the edge. A missing neighbor duplicates this block's own edge
	// (the old clamp semantics, world border only).
	if (bHasSplatControl)
	{
		BindGeneratedTerrainSplatMaterial(LandblockWord, LbX, LbY, Actor, TerrainComponent, IdxTex, WtTex,
			bPadded, ControlPadding);

		NominateVolcanicThermalLightCandidates(LandblockWord, LbX, LbY, Geometry, ThermalIdx, ThermalWt,
			ThermalControlRes);

		if (const FAcVolcanicGroundEnvelope* VolcanicEnvelope = FindVolcanicGroundEnvelope(LandblockWord))
		{
			if (!bVolcanicAshClutterLoaded)
			{
				AcVolcanicAshClutter::LoadPrototypes(VolcanicAshClutterMeshes);
				bVolcanicAshClutterLoaded = true;
			}
			AcVolcanicAshClutter::Realize(Actor, LandblockWord, LbX, LbY, *VolcanicEnvelope,
				Geometry, ThermalIdx, ThermalWt, ThermalControlRes, BakedTerrain->GetControlBytesPerTexel(),
				VolcanicAshClutterMeshes, Assets->GetRequestedWorldArtTerrainRendition() == 2);
			TInlineComponentArray<UMeshComponent*> ClutterMeshes(Actor);
			for (UMeshComponent* ClutterMesh : ClutterMeshes)
			{
				if (ClutterMesh && ClutterMesh->ComponentHasTag(AcVolcanicAshClutter::ComponentTag))
				{
					ApplySurfaceWeatherMaterials(ClutterMesh, LandblockWord,
						DefaultObjectWeatherResponseStrength, 0);
				}
			}
		}
	}

	if (bSnowShellWindowActive)
	{
		const int32 CenterX = static_cast<int32>((SnowShellCenterWord >> 8) & 0xff);
		const int32 CenterY = static_cast<int32>(SnowShellCenterWord & 0xff);
		if (FMath::Abs(LbX - CenterX) <= SnowShellWindowRadius &&
			FMath::Abs(LbY - CenterY) <= SnowShellWindowRadius)
		{
			EnsureSnowShellForTerrain(LandblockWord, Actor);
		}
	}
	UE_LOG(LogAcWorldStream, Verbose, TEXT("generated terrain landblock 0x%04X at (%.0f,%.0f)"), LandblockWord, Location.X, Location.Y);
	return Actor;
}

void UAcWorldStreamer::BuildGeneratedTerrainControlTextures(uint32 LandblockWord, int32 LbX, int32 LbY,
	int32 ControlPadding, UTexture2D*& OutIdxTex, UTexture2D*& OutWtTex, bool& bOutPadded,
	TArray<uint8>& OutThermalIdx, TArray<uint8>& OutThermalWt, int32& OutThermalControlRes,
	TArray<uint8>* OutPaddedIdx)
{
	// Fast path: a uniform (v3 kind-0) block whose 8 neighbors are all uniform with identical
	// bytes needs no gutter -- a 1x1 clamped texture IS the constant map. (46% of Dereth is
	// uniform ocean/inland, and almost all of it sits next to identical uniform blocks.)
	const FAcBakedTerrainReader::FAcControlV3Entry* Center = BakedTerrain->FindControlRecord(LandblockWord);
	bool bUniformIsland = (Center != nullptr && Center->Kind == 0);
	if (bUniformIsland)
	{
		for (int32 Dy = -1; Dy <= 1 && bUniformIsland; ++Dy)
			for (int32 Dx = -1; Dx <= 1 && bUniformIsland; ++Dx)
			{
				if (Dx == 0 && Dy == 0) { continue; }
				const int32 Nx = static_cast<int32>(LbX) + Dx, Ny = static_cast<int32>(LbY) + Dy;
				if (Nx < 0 || Nx > 255 || Ny < 0 || Ny > 255) { continue; } // world border: clamp is fine
				const FAcBakedTerrainReader::FAcControlV3Entry* N = BakedTerrain->FindControlRecord((static_cast<uint32>(Nx) << 8) | static_cast<uint32>(Ny));
				if (N != nullptr && (N->Kind != 0 || FMemory::Memcmp(N->Uniform, Center->Uniform, 4) != 0))
				{
					bUniformIsland = false;
				}
			}
	}
	if (bUniformIsland)
	{
		OutIdxTex = MakeControlTexture(1, Center->Uniform, 2, /*nearest*/ true);
		OutWtTex = MakeControlTexture(1, Center->Uniform + 2, 2, /*nearest*/ false);
		OutThermalIdx.Append(Center->Uniform, 2);
		OutThermalWt.Append(Center->Uniform + 2, 2);
		OutThermalControlRes = 1;
		TerrainRoadPresence.Add(LandblockWord, AcWorldStreamerPrivate::ControlPlaneHasRoad(OutThermalWt, 2));
	}
	else
	{
		TArray<uint8> CIdx, CWt;
		if (ReadControlPlanes(LandblockWord, CIdx, CWt))
		{
			const int32 N = BakedTerrain->GetControlResolution(), Bpt = BakedTerrain->GetControlBytesPerTexel(), M = N + 2 * ControlPadding;

			OutThermalIdx = CIdx;
			OutThermalWt = CWt;
			OutThermalControlRes = N;
			TerrainRoadPresence.Add(LandblockWord, AcWorldStreamerPrivate::ControlPlaneHasRoad(CWt, Bpt));
			TArray<uint8> PIdx, PWt;
			PIdx.SetNumUninitialized(static_cast<int64>(M) * M * Bpt);
			PWt.SetNumUninitialized(static_cast<int64>(M) * M * Bpt);
			CopyTerrainControlSection(PIdx, CIdx, N, Bpt, ControlPadding, 0, 0, true);
			CopyTerrainControlSection(PWt, CWt, N, Bpt, ControlPadding, 0, 0, true);
			// Neighbor gutters. For each of the 8 neighbors, copy the strip of its plane that
			// abuts this block; a missing/unreadable neighbor falls back to this block's own edge.
			// Cost note: this is up to 8 extra seek+inflate reads (~64 KB planes at res 128) per
			// non-uniform block spawn, on the game thread -- ~9x the old single read. Amortized by
			// gradual streaming and the uniform fast path above; if terrain stream-in ever hitches
			// in profiling, a small LRU of decoded planes is the obvious lever.
			TArray<uint8> NIdx, NWt;
			for (int32 Dy = -1; Dy <= 1; ++Dy)
				for (int32 Dx = -1; Dx <= 1; ++Dx)
				{
					if (Dx == 0 && Dy == 0) { continue; }
					const int32 NbX = static_cast<int32>(LbX) + Dx, NbY = static_cast<int32>(LbY) + Dy;
					const bool bHaveNb = NbX >= 0 && NbX <= 255 && NbY >= 0 && NbY <= 255 &&
						ReadControlPlanes((static_cast<uint32>(NbX) << 8) | static_cast<uint32>(NbY), NIdx, NWt);
					const TArray<uint8>& SIdx = bHaveNb ? NIdx : CIdx;
					const TArray<uint8>& SWt = bHaveNb ? NWt : CWt;
					CopyTerrainControlSection(PIdx, SIdx, N, Bpt, ControlPadding, Dx, Dy, bHaveNb);
					CopyTerrainControlSection(PWt, SWt, N, Bpt, ControlPadding, Dx, Dy, bHaveNb);
				}
			OutIdxTex = MakeControlTexture(M, PIdx.GetData(), Bpt, /*nearest*/ true);
			OutWtTex = MakeControlTexture(M, PWt.GetData(), Bpt, /*nearest*/ false);
			if (OutPaddedIdx)
			{
				*OutPaddedIdx = MoveTemp(PIdx);
			}
			bOutPadded = true;
		}
	}
}

void UAcWorldStreamer::BindGeneratedTerrainSplatMaterial(uint32 LandblockWord, int32 LbX, int32 LbY,
	AActor* Actor, UStaticMeshComponent* TerrainComponent, UTexture2D* IdxTex, UTexture2D* WtTex,
	bool bPadded, int32 ControlPadding)
{
	if (IdxTex && WtTex)
	{
		const FAcVolcanicGroundEnvelope* VolcanicEnvelope = FindVolcanicGroundEnvelope(LandblockWord);
		UMaterialInstanceDynamic* MID = UMaterialInstanceDynamic::Create(
			Assets->ResolveSurfaceShaderVariant(Assets->SplatMaterial,
				VolcanicEnvelope != nullptr,
				false), Actor);
		if (MID)
		{
			if (SnowAccumulationTexture)
			{
				MID->SetTextureParameterValue(TEXT("SnowDepthBuffer"), SnowAccumulationTexture);
				MID->SetVectorParameterValue(TEXT("SnowBufferScale"), SnowAccumulationScale);
				MID->SetVectorParameterValue(TEXT("SnowBufferOffset"), SnowAccumulationOffset);
			}
			if (Assets->SplatArray) { MID->SetTextureParameterValue(TEXT("TerrainArray"), Assets->SplatArray); }
			if (UAcRegionalScenerySubsystem* Regions = Actor->GetWorld()->GetSubsystem<UAcRegionalScenerySubsystem>())
			{
				Regions->BindObsidianSurface(*MID);
			}
			MID->SetTextureParameterValue(TEXT("ControlIdx"), IdxTex);
			MID->SetTextureParameterValue(TEXT("ControlWt"), WtTex);
			MID->SetScalarParameterValue(TEXT("UsePuddleCollectionMask"), 1.0f);
			ApplyCornerGroundParameters(
				MID, VolcanicEnvelope, Assets->GetRequestedWorldArtTerrainRendition() == 2);
			// Block -> control UV. Unpadded (uniform 1x1): block spans [0,1] as before. Padded:
			// the block interior spans [P/M, (P+N)/M], so compose uv' = uv * (N/M) + P/M into the
			// same scale/offset form the material evaluates.
			const float BlockCm = AcLandblockMeters * AcToUe;
			const float K = bPadded ? static_cast<float>(BakedTerrain->GetControlResolution()) / (BakedTerrain->GetControlResolution() + 2 * ControlPadding) : 1.0f;
			const float B = bPadded ? static_cast<float>(ControlPadding) / (BakedTerrain->GetControlResolution() + 2 * ControlPadding) : 0.0f;
			MID->SetVectorParameterValue(TEXT("ControlScale"), FLinearColor(K / BlockCm, -K / BlockCm, 0.f, 0.f));
			MID->SetVectorParameterValue(TEXT("ControlOffset"), FLinearColor(
				-static_cast<float>(LbX) * K + B, -static_cast<float>(LbY) * K + B, 0.f, 0.f));
			// One wt texel in control UV, for the material's ramp-widening 4-tap blur. The 1x1
			// uniform case keeps texel = 1: the clamped taps all read the single texel (no-op).
			MID->SetVectorParameterValue(TEXT("ControlTexel"), FLinearColor(
				1.0f / FMath::Max(1, WtTex->GetSizeX()), 1.0f / FMath::Max(1, WtTex->GetSizeY()), 0.f, 0.f));

			// Baked sky-coverage SDF (ADR 0016 P6A): if this block is roofed, bind its coverage plane so
			// the material gates the weather surface response (ground under a roof stays dry). Coverage
			// uses its OWN unpadded block->UV mapping (CoverageScale/Offset), NOT the control's padded
			// one: the control gutter fills a missing neighbour with its OWN edge (right for a road ramp),
			// but coverage must treat a missing neighbour as OPEN, so it can't share that padded plane.
			// A block with no entry is open only in a valid complete sparse v3 world. Invalid/corrupt
			// coverage fails the affected terrain dry instead of guessing open sky.
			if (!BakedTerrain->IsCoverageWorldValid() ||
				(BakedTerrain->HasCoverageRecord(LandblockWord) && ResolveCoverageTexture(LandblockWord) == nullptr))
			{
				MID->SetScalarParameterValue(TEXT("SurfaceResponseStrength"), 0.0f);
			}
			if (UTexture2D* CovTex = ResolveCoverageTexture(LandblockWord))
			{
				MID->SetTextureParameterValue(TEXT("Coverage"), CovTex);
				MID->SetVectorParameterValue(TEXT("CoverageScale"),
					FLinearColor(1.0f / BlockCm, -1.0f / BlockCm, 0.f, 0.f));
				MID->SetVectorParameterValue(TEXT("CoverageOffset"), FLinearColor(
					-static_cast<float>(LbX), -static_cast<float>(LbY), 0.f, 0.f));
				if (const FAcBakedTerrainReader::FAcCoverageEntry* Entry = BakedTerrain->FindCoverage(LandblockWord))
				{
					MID->SetScalarParameterValue(TEXT("CoverageRoofBaseM"), Entry->RoofBaseM);
					MID->SetScalarParameterValue(TEXT("CoverageRoofRangeM"), Entry->RoofRangeM);
					MID->SetScalarParameterValue(TEXT("CoverageHasHeight"), Entry->bHasHeight ? 1.0f : 0.0f);
				}
			}
			BindTownWear(MID, LandblockWord);
			TerrainComponent->SetMaterial(0, MID);
			// Physical road paving is added by the near-player paving window (TickRoadPaving),
			// not on stream-in, so a region crossing never instances a whole block at once.
		}
	}
}

// --- Visual-conformance offline capture (STAGE T5) ---
// Spawn/clear generated terrain for a known neighbourhood with NO live bridge, so a deterministic
// screenshot harness (ue/Tools/terrain_visual_capture.py) can frame it. Reuses SpawnTerrainGenerated
// and the TerrainActors map -- no second terrain code path. Terrain blobs are loaded at Initialize.

void UAcWorldStreamer::DebugInspectTerrainSlope()
{
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	APlayerController* PlayerController = World ? World->GetFirstPlayerController() : nullptr;
	if (World == nullptr || PlayerController == nullptr || WorldVertexDim <= 1)
	{
		UE_LOG(LogAcWorldStream, Warning, TEXT("ac.terrain.InspectSlope: no world, camera, or terrain data"));
		return;
	}

	FVector TraceStart;
	FVector TraceDirection;
	float MouseX = 0.0f;
	float MouseY = 0.0f;
	const bool bCursorAim =
		PlayerController->GetMousePosition(MouseX, MouseY) &&
		PlayerController->DeprojectScreenPositionToWorld(
			MouseX, MouseY, TraceStart, TraceDirection);
	if (!bCursorAim)
	{
		FRotator ViewRotation;
		PlayerController->GetPlayerViewPoint(TraceStart, ViewRotation);
		TraceDirection = ViewRotation.Vector();
	}
	FHitResult Hit;
	FCollisionQueryParams Query(SCENE_QUERY_STAT(AcInspectTerrainSlope), true);
	const FVector TraceEnd = TraceStart + TraceDirection * 500000.0f;
	TArray<FHitResult> Hits;
	World->LineTraceMultiByChannel(Hits, TraceStart, TraceEnd, ECC_Camera, Query);
	bool bHitTerrain = false;
	for (const FHitResult& Candidate : Hits)
	{
		for (const TPair<uint32, TWeakObjectPtr<AActor>>& Pair : TerrainActors)
		{
			if (Pair.Value.Get() == Candidate.GetActor())
			{
				Hit = Candidate;
				bHitTerrain = true;
				break;
			}
		}
		if (bHitTerrain) { break; }
	}
	if (!bHitTerrain)
	{
		UE_LOG(LogAcWorldStream, Warning,
			TEXT("ac.terrain.InspectSlope: %s trace found no generated terrain (%d hit(s))"),
			bCursorAim ? TEXT("cursor") : TEXT("camera-center"), Hits.Num());
		return;
	}

	const FVector AbsoluteUe = Hit.ImpactPoint + FVector(World->OriginLocation);
	const float AcX = AbsoluteUe.X / AcToUe;
	const float AcY = -AbsoluteUe.Y / AcToUe;
	const int32 LbX = FMath::FloorToInt(AcX / AcLandblockMeters);
	const int32 LbY = FMath::FloorToInt(AcY / AcLandblockMeters);
	if (LbX < 0 || LbX > 0xFF || LbY < 0 || LbY > 0xFF)
	{
		UE_LOG(LogAcWorldStream, Warning, TEXT("ac.terrain.InspectSlope: hit outside AC world (%g, %g)"),
			AcX, AcY);
		return;
	}

	const uint32 Word = (static_cast<uint32>(LbX) << 8) | static_cast<uint32>(LbY);
	const FAcLandblockTerrain* Terrain = WorldTerrain.Find(Word);
	if (Terrain == nullptr)
	{
		UE_LOG(LogAcWorldStream, Warning, TEXT("ac.terrain.InspectSlope: no terrain record for 0x%04X"), Word);
		return;
	}

	const int32 CD = WorldVertexDim - 1;
	const float LocalX = AcX - LbX * AcLandblockMeters;
	const float LocalY = AcY - LbY * AcLandblockMeters;
	const int32 CellX = FMath::Clamp(FMath::FloorToInt(LocalX / WorldCellSizeM), 0, CD - 1);
	const int32 CellY = FMath::Clamp(FMath::FloorToInt(LocalY / WorldCellSizeM), 0, CD - 1);
	auto HeightCm = [&](int32 X, int32 Y)
	{
		int32 OwnerLbX, OwnerLbY, VertexX, VertexY;
		AcTerrainMath::AcNeighborVertex(
			LbX, LbY, X, Y, WorldVertexDim, OwnerLbX, OwnerLbY, VertexX, VertexY);
		const uint32 OwnerWord =
			(static_cast<uint32>(OwnerLbX) << 8) | static_cast<uint32>(OwnerLbY);
		const FAcLandblockTerrain* Owner = WorldTerrain.Find(OwnerWord);
		if (Owner == nullptr)
		{
			Owner = Terrain;
			VertexX = FMath::Clamp(X, 0, CD);
			VertexY = FMath::Clamp(Y, 0, CD);
		}
		return WorldHeightTable[Owner->Height[VertexX * WorldVertexDim + VertexY]] * AcToUe;
	};
	const float LL = HeightCm(CellX, CellY);
	const float LR = HeightCm(CellX + 1, CellY);
	const float TL = HeightCm(CellX, CellY + 1);
	const float TR = HeightCm(CellX + 1, CellY + 1);
	const float CS = WorldCellSizeM * AcToUe;
	const bool bSplit = AcTerrainMath::AcSplitDir(LbX, LbY, CellX, CellY);
	auto TriangleUp = [&](float Ax, float Ay, float Az, float Bx, float By, float Bz,
		float Cx, float Cy, float Cz)
	{
		return AcTerrainMath::AcTriangleUp({ Ax, Ay, Az }, { Bx, By, Bz }, { Cx, Cy, Cz });
	};
	const float TriangleUpA = bSplit
		? TriangleUp(0, 0, LL, CS, 0, LR, 0, -CS, TL)
		: TriangleUp(0, 0, LL, CS, 0, LR, CS, -CS, TR);
	const float TriangleUpB = bSplit
		? TriangleUp(CS, 0, LR, CS, -CS, TR, 0, -CS, TL)
		: TriangleUp(0, -CS, TL, 0, 0, LL, CS, -CS, TR);
	const float U = FMath::Clamp(LocalX / WorldCellSizeM - CellX, 0.0f, 1.0f);
	const float V = FMath::Clamp(LocalY / WorldCellSizeM - CellY, 0.0f, 1.0f);
	const int32 Triangle = bSplit ? (U + V <= 1.0f ? 0 : 1) : (V <= U ? 0 : 1);
	const float RmsUp = AcTerrainMath::AcCellRmsUp(CS, LL, LR, TL, TR);
	const float DerivativeGate = AcTerrainMath::AcPuddleSlopeGate(
		Triangle == 0 ? TriangleUpA : TriangleUpB);
	const float TwistGate = AcTerrainMath::AcPuddleSlopeGate(
		AcTerrainMath::AcCellTwistUp(CS, LL, LR, TL, TR));
	auto VertexGate = [&](int32 X, int32 Y)
	{
		return AcTerrainMath::AcPuddleSlopeGate(
			AcTerrainMath::AcVertexReliefUp(CS, HeightCm(X, Y),
				HeightCm(X - 1, Y), HeightCm(X + 1, Y),
				HeightCm(X, Y - 1), HeightCm(X, Y + 1)));
	};
	const float LLGate = VertexGate(CellX, CellY);
	const float LRGate = VertexGate(CellX + 1, CellY);
	const float TLGate = VertexGate(CellX, CellY + 1);
	const float TRGate = VertexGate(CellX + 1, CellY + 1);
	const float BaseGate = AcTerrainMath::AcTriangleInterpolate(
		bSplit, U, V, LLGate, LRGate, TLGate, TRGate);
	UE_LOG(LogAcWorldStream, Display,
		TEXT("ac.terrain.InspectSlope: aim=%s screen=(%.1f,%.1f) hit=(%.1f,%.1f,%.1f)m ")
		TEXT("word=0x%04X cell=(%d,%d) uv=(%.3f,%.3f) ")
		TEXT("split=%d tri=%d heights_cm=(%.1f,%.1f,%.1f,%.1f) tri_up=(%.6f,%.6f) ")
		TEXT("rms_up=%.6f derivative_gate=%.6f twist_gate=%.6f ")
		TEXT("vertex_relief_gate=(%.6f,%.6f,%.6f,%.6f) ")
		TEXT("final_authored_gate=%.6f"),
		bCursorAim ? TEXT("cursor") : TEXT("camera-center"), MouseX, MouseY,
		AcX, AcY, AbsoluteUe.Z / AcToUe, Word, CellX, CellY, U, V,
		bSplit ? 1 : 0, Triangle, LL, LR, TL, TR, TriangleUpA, TriangleUpB,
		RmsUp, DerivativeGate, TwistGate,
		LLGate, LRGate, TLGate, TRGate, BaseGate);
}

bool UAcWorldStreamer::GetTerrainVertex(
	uint32 LandblockWord, int32 VertexX, int32 VertexY, float& OutHeightCm, uint8& OutType) const
{
	const FAcLandblockTerrain* Terrain = FindRenderTerrain(LandblockWord);
	const int32 Dimension = WorldVertexDim > 1 ? WorldVertexDim : 9;
	const int32 Count = Dimension * Dimension;
	if (!Terrain || VertexX < 0 || VertexY < 0 || VertexX >= Dimension ||
		VertexY >= Dimension || Terrain->Height.Num() != Count || Terrain->Terrain.Num() != Count)
	{
		return false;
	}
	const int32 Index = VertexX * Dimension + VertexY;
	if (!UsesDatOutdoorTerrain(LandblockWord) && !WorldHeightTable.IsValidIndex(Terrain->Height[Index]))
	{
		return false;
	}
	OutHeightCm = RenderTerrainHeight(LandblockWord, VertexX, VertexY, *Terrain);
	OutType = static_cast<uint8>((Terrain->Terrain[Index] >> 2) & 0x1f);
	return true;
}

uint32 UAcWorldStreamer::GetOriginalViewSurfaceCode(uint32 LandblockWord, int32 X, int32 Y, int32 Step) const
{
	const FAcLandblockTerrain* Terrain = FindRenderTerrain(LandblockWord);
	const int32 Dimension = WorldVertexDim > 1 ? WorldVertexDim : 9;
	if (!Terrain || X < 0 || Y < 0 || X + Step >= Dimension || Y + Step >= Dimension
		|| Terrain->Terrain.Num() != Dimension * Dimension)
	{
		return 0u;
	}
	const int32 SouthWest = X * Dimension + Y;
	const int32 SouthEast = SouthWest + Step * Dimension;
	const uint16 Corners[] = {Terrain->Terrain[SouthWest], Terrain->Terrain[SouthEast],
		Terrain->Terrain[SouthEast + Step], Terrain->Terrain[SouthWest + Step]};
	uint32 Code = (Step == 1 ? 1u : 4u) << 28;
	for (int32 Corner = 0; Corner < UE_ARRAY_COUNT(Corners); ++Corner)
	{
		const uint32 Word = Corners[Corner];
		Code |= (Word & 3u) << (26 - 2 * Corner);
		Code |= ((Word >> 2) & 0x1fu) << (15 - 5 * Corner);
	}
	return Code;
}

bool UAcWorldStreamer::GetTerrainHeightAtAcCm(double AcXcm, double AcYcm, float& OutHeightCm) const
{
	const double AcX = AcXcm / 100.0;
	const double AcY = AcYcm / 100.0;
	const int32 LbX = FMath::FloorToInt(static_cast<float>(AcX / AcLandblockMeters));
	const int32 LbY = FMath::FloorToInt(static_cast<float>(AcY / AcLandblockMeters));
	if (LbX < 0 || LbX > 0xff || LbY < 0 || LbY > 0xff)
	{
		return false;
	}
	const uint32 Word = (static_cast<uint32>(LbX) << 8) | static_cast<uint32>(LbY);
	const FAcLandblockTerrain* Terrain = FindRenderTerrain(Word);
	if (!Terrain)
	{
		return false;
	}
	const int32 VertexDim = WorldVertexDim > 1 ? WorldVertexDim : 9;
	const int32 CellDim = VertexDim - 1;
	const float CellSize = WorldCellSizeM > 0.0f ? WorldCellSizeM : 24.0f;
	const float LocalX = static_cast<float>(AcX - LbX * AcLandblockMeters);
	const float LocalY = static_cast<float>(AcY - LbY * AcLandblockMeters);
	const int32 CellX = FMath::Clamp(FMath::FloorToInt(LocalX / CellSize), 0, CellDim - 1);
	const int32 CellY = FMath::Clamp(FMath::FloorToInt(LocalY / CellSize), 0, CellDim - 1);
	auto HeightCm = [&](int32 X, int32 Y)
	{
		int32 OwnerLbX = 0;
		int32 OwnerLbY = 0;
		int32 VertexX = 0;
		int32 VertexY = 0;
		AcTerrainMath::AcNeighborVertex(
			LbX, LbY, X, Y, VertexDim, OwnerLbX, OwnerLbY, VertexX, VertexY);
		const uint32 OwnerWord =
			(static_cast<uint32>(OwnerLbX) << 8) | static_cast<uint32>(OwnerLbY);
		const FAcLandblockTerrain* Owner = FindRenderTerrain(OwnerWord);
		if (!Owner)
		{
			Owner = Terrain;
			VertexX = FMath::Clamp(X, 0, CellDim);
			VertexY = FMath::Clamp(Y, 0, CellDim);
			return RenderTerrainHeight(Word, VertexX, VertexY, *Owner);
		}
		return RenderTerrainHeight(OwnerWord, VertexX, VertexY, *Owner);
	};
	const float LL = HeightCm(CellX, CellY);
	const float LR = HeightCm(CellX + 1, CellY);
	const float TL = HeightCm(CellX, CellY + 1);
	const float TR = HeightCm(CellX + 1, CellY + 1);
	const float U = FMath::Clamp(LocalX / CellSize - CellX, 0.0f, 1.0f);
	const float V = FMath::Clamp(LocalY / CellSize - CellY, 0.0f, 1.0f);
	// Bilinear across the cell corners: within the authored cell twist of the exact
	// split-triangle surface, which is far inside the hover guard's tolerance band.
	OutHeightCm = UsesDatOutdoorTerrain(Word) ? AcTerrainMath::AcTriangleInterpolate(
		AcTerrainMath::AcSplitDir(LbX, LbY, CellX, CellY), U, V, LL, LR, TL, TR)
		: FMath::Lerp(FMath::Lerp(LL, LR, U), FMath::Lerp(TL, TR, U), V);
	return true;
}

void UAcWorldStreamer::DebugSpawnNeighborhood(uint32 CenterWord, int32 Radius)
{
	if (WorldTerrain.Num() == 0 || WorldHeightTable.Num() == 0)
	{
		UE_LOG(LogAcWorldStream, Warning, TEXT("TerrainProofSpawn: no terrain world loaded (need staged terrain_world.bin)"));
		return;
	}
	const int32 CX = static_cast<int32>((CenterWord >> 8) & 0xFF), CY = static_cast<int32>(CenterWord & 0xFF);
	const int32 R = FMath::Clamp(Radius, 0, AcGroundWindow::MaxRadius);
	int32 Spawned = 0;
	for (int32 Dy = -R; Dy <= R; ++Dy)
	{
		for (int32 Dx = -R; Dx <= R; ++Dx)
		{
			const int32 X = CX + Dx, Y = CY + Dy;
			if (X < 0 || X > 0xFF || Y < 0 || Y > 0xFF) { continue; }
			const uint32 W = (static_cast<uint32>(X) << 8) | static_cast<uint32>(Y);
			if (TerrainActors.Contains(W)) { continue; }
			if (AActor* A = SpawnTerrainGenerated(W))
			{
				AddTerrainActorEntry(W, A);
				TerrainStreamGenerations.Add(W, AllocateTerrainStreamGeneration());
				++Spawned;
			}
		}
	}
	UE_LOG(LogAcWorldStream, Log, TEXT("TerrainProofSpawn: 0x%04X radius %d -> %d terrain actors"),
		CenterWord, R, Spawned);
}

void UAcWorldStreamer::DebugClearGeneratedTerrain()
{
	for (TPair<uint32, TWeakObjectPtr<AActor>>& P : TerrainActors)
	{
		if (P.Value.IsValid()) { P.Value->Destroy(); }
	}
	ClearTerrainActorEntries();
	TerrainStreamGenerations.Empty();
	WaterOwnershipResourceStates.Empty();
	WaterCoverageValidityTextures.Empty();
	WaterRouteBoundaryTextures.Empty();
	UE_LOG(LogAcWorldStream, Log, TEXT("TerrainProofClear: generated terrain destroyed"));
}

namespace
{
	UAcWorldStreamer* FindStreamer(UWorld* World)
	{
		UAcBridgeSubsystem* Sub = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
		return Sub ? Sub->GetDomain<UAcWorldStreamer>() : nullptr;
	}

	FAutoConsoleCommandWithWorldAndArgs GTerrainProofSpawnCmd(
		TEXT("ac.TerrainProofSpawn"),
		TEXT("Visual conformance: spawn generated terrain for a landblock neighbourhood offline. "
		     "Args: <hexWord> [radius]  e.g.  ac.TerrainProofSpawn A9B4 1"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda(
			[](const TArray<FString>& Args, UWorld* World)
			{
				UAcWorldStreamer* S = FindStreamer(World);
				if (S == nullptr)
				{
					UE_LOG(LogAcWorldStream, Warning, TEXT("ac.TerrainProofSpawn: no AcBridge subsystem/streamer in this world"));
					return;
				}
				const uint32 Word = Args.Num() > 0
					? static_cast<uint32>(FCString::Strtoi(*Args[0], nullptr, 16)) : 0xA9B4u;
				const int32 Radius = Args.Num() > 1 ? FCString::Atoi(*Args[1]) : 1;
				S->DebugSpawnNeighborhood(Word, Radius);
			}));

	FAutoConsoleCommandWithWorld GTerrainProofClearCmd(
		TEXT("ac.TerrainProofClear"),
		TEXT("Visual conformance: destroy all generated terrain actors spawned by ac.TerrainProofSpawn."),
		FConsoleCommandWithWorldDelegate::CreateLambda(
			[](UWorld* World)
			{
				if (UAcWorldStreamer* S = FindStreamer(World)) { S->DebugClearGeneratedTerrain(); }
			}));

	FAutoConsoleCommandWithWorld GVolcanicThermalDumpCmd(
		TEXT("ac.volcanic.DumpThermalLights"),
		TEXT("Log every nominated volcanic thermal-light candidate per landblock and the live pool."),
		FConsoleCommandWithWorldDelegate::CreateLambda(
			[](UWorld* World)
			{
				if (UAcWorldStreamer* S = FindStreamer(World)) { S->DumpVolcanicThermalLights(); }
			}));

	FAutoConsoleCommandWithWorld GTerrainInspectSlopeCmd(
		TEXT("ac.terrain.InspectSlope"),
		TEXT("Trace the mouse cursor (camera-center fallback) and log terrain heights and slope gates."),
		FConsoleCommandWithWorldDelegate::CreateLambda(
			[](UWorld* World)
			{
				if (UAcWorldStreamer* S = FindStreamer(World)) { S->DebugInspectTerrainSlope(); }
			}));

	// Cold-stream profiler dump (pairs with ac.stream.Profile): print the cumulative per-system spawn
	// cost split (load vs build) and reset the totals, so a run can be baselined then re-measured.
	FAutoConsoleCommandWithWorld GStreamDumpStatsCmd(
		TEXT("ac.stream.DumpStats"),
		TEXT("Log cumulative world-stream spawn cost (load vs build, per system) and reset the totals."),
		FConsoleCommandWithWorldDelegate::CreateLambda(
			[](UWorld* World)
			{
				if (UAcWorldStreamer* S = FindStreamer(World)) { S->DumpStreamProfile(/*bReset=*/true); }
			}));
}

AActor* UAcWorldStreamer::SpawnTerrain(uint32 LandblockWord, bool* bOutDefinitiveAssetFailure)
{
	if (bOutDefinitiveAssetFailure) { *bOutDefinitiveAssetFailure = false; }
	// Prefer the full-world generated heightmesh (ADR 0003); fall back to an imported region mesh if the
	// terrain blob isn't present (or lacks this landblock).
	const bool bHasGeneratedTerrain = FindRenderTerrain(LandblockWord) != nullptr;
	if (bHasGeneratedTerrain)
	{
		if (AActor* Gen = SpawnTerrainGenerated(LandblockWord))
		{
			Gen->Tags.AddUnique(TEXT("AcTerrainSurface"));
			return Gen;
		}
	}
	if (UsesDatOutdoorTerrain(LandblockWord))
	{
		return nullptr;
	}
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	if (World == nullptr)
	{
		return nullptr;
	}
	// No cube fallback for terrain: if this landblock's heightmesh hasn't been imported,
	// leave it un-mirrored rather than carpeting the world with a placeholder.
	bool bPending = false;
	UStaticMesh* MeshAsset = Assets->ResolveLandblockMesh(LandblockWord, &bPending);
	if (MeshAsset == nullptr)
	{
		// A generated mesh/build failure is transient and must continue blocking the bulk ACK.
		// Only a block that depends solely on the imported path can be definitively absent.
		if (!bHasGeneratedTerrain && !bPending && bOutDefinitiveAssetFailure)
		{
			*bOutDefinitiveAssetFailure = true;
		}
		return nullptr;
	}

	// Landblock origin placed under the same C = (x,-y,z) convention as objects (negate Y,
	// AC m -> UE cm). Identity rotation: the heightmesh verts are baked in C and span the
	// block locally, so origin + local lands every vertex at C(world).
	const float LandblockX = static_cast<float>((LandblockWord >> 8) & 0xFF);
	const float LandblockY = static_cast<float>(LandblockWord & 0xFF);
	const FVector Location = AcUtil::AcWorldToUe(
		FVector(LandblockX * AcLandblockMeters, LandblockY * AcLandblockMeters, 0.0f), World);

	FActorSpawnParameters Params;
	Params.ObjectFlags |= RF_Transient;
	Params.bDeferConstruction = true;
	const FTransform SpawnTransform(FQuat::Identity, Location);
	AStaticMeshActor* Actor = World->SpawnActor<AStaticMeshActor>(
		AStaticMeshActor::StaticClass(), SpawnTransform, Params);
	if (Actor == nullptr)
	{
		return nullptr;
	}
	if (UStaticMeshComponent* Mesh = Actor->GetStaticMeshComponent())
	{
		Mesh->SetMobility(EComponentMobility::Movable);
		Mesh->SetStaticMesh(MeshAsset);
		Mesh->bCastShadowAsTwoSided = true; // single-sided heightmesh; see SpawnTerrainGenerated
		Mesh->bCastContactShadow = false; // false contact-shadow bands; see SpawnTerrainGenerated
		// A catalog-routed landblock mesh keeps its own authored material: there is no shared region
		// splat MID to instance from (the imported region control maps are retired).
	}
	Actor->FinishSpawning(SpawnTransform);
	Actor->Tags.AddUnique(TEXT("AcTerrainSurface"));
	if (UStaticMeshComponent* Mesh = Actor->GetStaticMeshComponent())
	{
		// FinishSpawning reapplies the native component defaults. Make the final physics state
		// the camera/weather-only complex collision profile used by the generated terrain path.
		Mesh->SetMobility(EComponentMobility::Static);
		AcUtil::EnableCameraCollision(Mesh);
#if WITH_EDITOR
		Mesh->SetCollisionResponseToChannel(ECC_WorldStatic, ECR_Block);
#endif
	}
	UE_LOG(LogAcWorldStream, Verbose, TEXT("spawn terrain landblock 0x%04X at (%.0f,%.0f)"),
		LandblockWord, Location.X, Location.Y);
	return Actor;
}


void UAcWorldStreamer::GetTerrainControlDimensions(int32& OutResolution, int32& OutBytesPerTexel) const
{
	OutResolution = BakedTerrain->GetControlResolution();
	OutBytesPerTexel = BakedTerrain->GetControlBytesPerTexel();
}
