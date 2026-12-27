// ============================================================================
// Terrain streaming: world/control/cut blobs, runtime heightmesh generation,
// imported terrain fallback, and visual-conformance debug commands.
// ============================================================================

#include "AcWorldStreamer.h"
#include "AcWorldStreamerState.h"
#include "AcBakedTerrainReader.h"
#include "AcWaterOwnershipService.h"
#include "AcRegionalScenery.h"
#include "AcWorldStreamerHelpers.h"
#include "AcWorldStreamerTick.h"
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
#include "Util/AcSeasonTerrainCover.h"
#include "Util/AcSeasonVegetation.h"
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
#include "Async/Async.h"
#include "Misc/App.h"
#include "Misc/Compression.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

#include "AcBridgeLog.h"
#include "Util/AcSpringAridity.h"
#include "Util/AcAutumnGround.h"
#include "Util/AcWinterShelter.h"

using AcUtil::AcToUe;            // AC meters -> UE centimeters (Util/AcFrameMath.h)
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
	State().SpringAridityBlocks.Reset();
	State().SpringGroundBlocks.Reset();
	State().WinterShelterBlocks.Reset();
	AcWorldStreamerVolcanic::BuildVolcanicGroundEnvelopes(
		State().WorldTerrain, State().WorldVertexDim, State().WorldCellSizeM, State().VolcanicGroundEnvelopes);
	UE_LOG(LogAcWorldStream, Log, TEXT("volcanic ground envelopes: %d landblocks"),
		State().VolcanicGroundEnvelopes.Num());
	AcWorldStreamerWaterFlow::BuildRiverFlowField(
		State().WorldTerrain, State().WorldHeightTable, State().WorldVertexDim, State().RiverFlowField);
	UE_LOG(LogAcWorldStream, Log, TEXT("river flow field: %d running-water vertices"),
		State().RiverFlowField.Num());
	BuildSeaExposure();
}

float UAcWorldStreamer::GetRiverSpeed(int32 GridX, int32 GridY) const
{
	return GetRiverFlow(GridX, GridY).Z;
}

FVector3f UAcWorldStreamer::GetRiverFlow(int32 GridX, int32 GridY) const
{
	const FVector3f* Flow = State().RiverFlowField.Find(AcWorldStreamerWaterFlow::PackGlobalVertexKey(GridX, GridY));
	return Flow ? *Flow : FVector3f::ZeroVector;
}

const FAcVolcanicGroundEnvelope* UAcWorldStreamer::FindVolcanicGroundEnvelope(uint32 LandblockWord) const
{
	return State().VolcanicGroundEnvelopes.Find(LandblockWord);
}

UMaterialInterface* UAcWorldStreamer::FindNativeGround(uint32 LandblockWord) const
{
	if (!Assets || UsesDatOutdoorTerrain(LandblockWord))
	{
		return nullptr;
	}
	// The ground's control plane has a gutter of its neighbours' (SeasonControlPadding), 15 m of a 24 m cell: past the
	// middle of the cell, so the types one vertex over the edge show in it too.
	const int32 Dimension = State().WorldVertexDim > 1 ? State().WorldVertexDim : 9;
	const int32 East = static_cast<int32>(LandblockWord >> 8);
	const int32 North = static_cast<int32>(LandblockWord & 0xFFu);
	TArray<uint8> Types;
	const auto AddTypes = [this, Dimension, East, North, &Types](int32 BlockX, int32 BlockY)
	{
		const FIntPoint Block(East + BlockX, North + BlockY);
		const FAcLandblockTerrain* Terrain = Block.X >= 0 && Block.X <= 0xFF && Block.Y >= 0 && Block.Y <= 0xFF
			? FindRenderTerrain(static_cast<uint32>(Block.X << 8 | Block.Y)) : nullptr;
		if (!Terrain || Terrain->Terrain.Num() != Dimension * Dimension)
		{
			return;
		}
		// The edge itself is both blocks'.
		const auto First = [Dimension](int32 Step) { return Step < 0 ? Dimension - 2 : Step; };
		const auto Last = [Dimension](int32 Step) { return Step > 0 ? 1 : Step < 0 ? Dimension - 2 : Dimension - 1; };
		for (int32 X = First(BlockX); X <= Last(BlockX); ++X)
		{
			for (int32 Y = First(BlockY); Y <= Last(BlockY); ++Y)
			{
				Types.Add(static_cast<uint8>((Terrain->Terrain[X * Dimension + Y] >> 2) & 0x1f));
			}
		}
	};
	for (int32 BlockX = -1; BlockX <= 1; ++BlockX)
	{
		for (int32 BlockY = -1; BlockY <= 1; ++BlockY)
		{
			AddTypes(BlockX, BlockY);
		}
	}
	return Assets->ResolveSurfaceShaderVariant(Assets->SplatMaterial, FindVolcanicGroundEnvelope(LandblockWord) != nullptr,
		AcWorldStreamerPrivate::ShowsObsidianGround(LandblockWord, Types));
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
	const int32 Dimension = State().WorldVertexDim > 1 ? State().WorldVertexDim : 9;
	const float CellSize = State().WorldCellSizeM > 0.0f ? State().WorldCellSizeM : 24.0f;
	if (!T || T->Terrain.Num() != Dimension * Dimension)
	{
		return false;
	}
	const int32 X = FMath::Clamp(FMath::RoundToInt(AcLocalOrigin.X / CellSize), 0, Dimension - 1);
	const int32 Y = FMath::Clamp(FMath::RoundToInt(AcLocalOrigin.Y / CellSize), 0, Dimension - 1);
	OutWord = T->Terrain[X * Dimension + Y];
	return true;
}

float UAcWorldStreamer::SampleAutumnWoodland(uint32 LandblockWord, const FVector& AcLocalOrigin) const
{
	const FAcLandblockTerrain* Terrain = FindRenderTerrain(LandblockWord);
	return Terrain ? AcAutumnGround::WoodlandAt(Terrain->Terrain,
		FVector2D(AcLocalOrigin.X, AcLocalOrigin.Y) / AcSpringAridity::BlockMeters) : 0.0f;
}

float UAcWorldStreamer::SampleWinterCover(uint32 LandblockWord, const FVector& AcLocalOrigin) const
{
	return AcSeasonClamp01(SampleWinterLoad(LandblockWord, AcLocalOrigin));
}

float UAcWorldStreamer::SampleWinterLoad(uint32 LandblockWord, const FVector& AcLocalOrigin) const
{
	const FAcLandblockTerrain* T = FindRenderTerrain(LandblockWord);
	if (!T)
	{
		return 0.0f;
	}
	const float TerrainAffinity = AcSeasonVegetation::RootCover(T->Terrain, State().WorldVertexDim > 1 ? State().WorldVertexDim : 9,
		State().WorldCellSizeM > 0.0f ? State().WorldCellSizeM : 24.0f, AcLocalOrigin.X, AcLocalOrigin.Y);
	return WinterPlacementLoad(TerrainAffinity,
		(LandblockWord >> 8) * AcLandblockMeters + AcLocalOrigin.X,
		(LandblockWord & 0xff) * AcLandblockMeters + AcLocalOrigin.Y);
}

float UAcWorldStreamer::WinterPlacementLoad(float TerrainAffinity, double AcXM, double AcYM) const
{
	float HeightCm = 0.0f;
	// #8155: a sheltered place takes less of Winter, whatever its terrain: every placement, plant, drift and print reads
	// its load here.
	const float Affinity = TerrainAffinity > 0.0f
		? AcWinterShelter::Apply(TerrainAffinity, SampleWinterShelter(AcXM, AcYM)) : 0.0f;
	if (Affinity <= 0.0f || !GetTerrainHeightAtAcCm(AcXM * AcToUe, AcYM * AcToUe, HeightCm))
	{
		return 0.0f;
	}
	return AcSeasonSiteCover(Affinity, static_cast<float>(AcYM), HeightCm / AcToUe);
}

// --- Terrain geometry source for the meshrep precompute walker (issue #1182) ---
// The walker runs in a commandlet with no bridge subsystem and no world; it needs only the two
// blobs the geometry build reads. Everything else Initialize does (manifests, delegates, water,
// the mesh-rep queues) stays untouched, and Shutdown closes exactly what this opened.
bool UAcWorldStreamer::InitializeTerrainGeometrySource()
{
	LoadTerrainWorld();
	LoadTerrainCutMask();
	if (State().WorldTerrain.Num() == 0 || State().WorldVertexDim <= 1 || State().WorldHeightTable.Num() == 0)
	{
		return false;
	}
	// The cells each block's field carves out (#4021), loaded as the runtime loads them (the
	// packed blob, else the JSON manifest) so the walker's keys match the runtime's.
	LoadEnvCellManifest();
	// The streamer tolerates a blob that ends mid-record (it streams what loaded); a shipped
	// cache authored from one would silently lack landblocks, so the walker requires every
	// declared record.
	if (State().WorldTerrain.Num() != State().WorldTerrainDeclaredCount)
	{
		UE_LOG(LogAcWorldStream, Error,
			TEXT("terrain_world.bin declares %d landblocks but %d loaded; refusing to precompute from a truncated blob"),
			State().WorldTerrainDeclaredCount, State().WorldTerrain.Num());
		return false;
	}
	return true;
}

void UAcWorldStreamer::ShutdownTerrainGeometrySource()
{
	BakedTerrain->ResetGeometrySource();
	State().EnvCellsBin = FAcPlacementBin();
	State().EnvCellsByCell.Empty();
	State().RoomsSeenFromOutside.Empty();
	State().TerrainGroundCache.Empty();
	State().TerrainGroundCacheOrder.Empty();
	State().WorldTerrain.Empty();
	++State().TerrainSourceRevision;
	State().WorldHeightTable.Empty();
	State().WorldTerrainDeclaredCount = 0;
	State().WorldVertexDim = 0;
	State().WorldCellSizeM = 0.0f;
}

void UAcWorldStreamer::GetTerrainLandblockWords(TArray<uint32>& OutWords) const
{
	State().WorldTerrain.GetKeys(OutWords);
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
	if (!T || (!bDat && (State().WorldVertexDim <= 1 || State().WorldHeightTable.IsEmpty())))
	{
		return false;
	}
	const int32 VD = bDat ? 9 : State().WorldVertexDim, CD = VD - 1;
	const float CS = (bDat ? 24.0f : State().WorldCellSizeM) * AcToUe;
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
			const float InvBlockM = 1.0f / (CD * State().WorldCellSizeM);      // 1/192
			for (int32 vi = 0; vi < NumVerts; ++vi)
			{
				// A clipped output triangle comes from one source heightmesh cell. Use its
				// centroid to select that cell once for all three corners; exact split interpolation
				// is continuous on cell edges and the diagonal.
				const int32 TriangleStart = (vi / 3) * 3;
				const float CenterGx = (F[TriangleStart * 2] +
					F[(TriangleStart + 1) * 2] + F[(TriangleStart + 2) * 2]) /
					(3.0f * State().WorldCellSizeM);
				const float CenterGy = (F[TriangleStart * 2 + 1] +
					F[(TriangleStart + 1) * 2 + 1] + F[(TriangleStart + 2) * 2 + 1]) /
					(3.0f * State().WorldCellSizeM);
				const int32 cx = FMath::Clamp(static_cast<int32>(CenterGx), 0, CD - 1);
				const int32 cy = FMath::Clamp(static_cast<int32>(CenterGy), 0, CD - 1);
				const bool bSplit = AcTerrainMath::AcSplitDir(LbX, LbY, cx, cy);

				// Reconstruct one clip vertex (landblock-local metres mx,my) on the source
				// triangle: exact height and face-local feather, bilinear lighting normal, UV.
				const float mx = F[vi * 2], my = F[vi * 2 + 1];
				const float gx = mx / State().WorldCellSizeM, gy = my / State().WorldCellSizeM; // grid coords 0..CD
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
	if (const TSharedPtr<const FAcTerrainGroundCoverage>* Cached = State().TerrainGroundCache.Find(LandblockWord))
	{
		const TSharedPtr<const FAcTerrainGroundCoverage> Ground = *Cached;
		KeepTerrainGround(LandblockWord, Ground);
		return Ground;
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
	KeepTerrainGround(LandblockWord, Ground);
	return Ground;
}

void UAcWorldStreamer::KeepTerrainGround(uint32 CacheKey, const TSharedPtr<const FAcTerrainGroundCoverage>& Ground)
{
	State().TerrainGroundCacheOrder.Remove(CacheKey);
	State().TerrainGroundCacheOrder.Add(CacheKey);
	State().TerrainGroundCache.Add(CacheKey, Ground);
	if (State().TerrainGroundCacheOrder.Num() > TerrainGroundCacheEntries)
	{
		State().TerrainGroundCache.Remove(State().TerrainGroundCacheOrder[0]);
		State().TerrainGroundCacheOrder.RemoveAt(0);
	}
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
	bool bCellsRead = true;
	if (State().EnvCellsBin.IsBacked())
	{
		TArray<TPair<uint16, FAcEnvCell>> Cells;
		uint32 Declared = 0;
		bCellsRead = ReadEnvCellBlock(LandblockWord, Cells, Declared);
		if (bCellsRead)
		{
			for (const TPair<uint16, FAcEnvCell>& Cell : Cells) { Add(Cell.Key, Cell.Value); }
		}
	}
	else
	{
		for (const TPair<uint32, FAcEnvCell>& Cell : State().EnvCellsByCell)
		{
			if ((Cell.Key >> 16) == LandblockWord) { Add(static_cast<uint16>(Cell.Key & 0xFFFF), Cell.Value); }
		}
	}
	Ordered.Sort([](const auto& A, const auto& B) { return A.Key < B.Key; });
	OutCells.Reserve(Ordered.Num());
	for (const TPair<uint16, AcTerrainMeshRep::FTerrainCarveCell>& Cell : Ordered) { OutCells.Add(Cell.Value); }

	const bool bDat = UsesDatOutdoorTerrain(LandblockWord);
	const int32 VertexDim = bDat ? 9 : State().WorldVertexDim;
	const FAcLandblockTerrain* Terrain = FindRenderTerrain(LandblockWord);
	if (Terrain && VertexDim > 1 && Terrain->Terrain.Num() == VertexDim * VertexDim)
	{
		TArray<uint8> Types;
		TArray<float> HeightsCm;
		for (int32 X = 0; X < VertexDim; ++X)
		{
			for (int32 Y = 0; Y < VertexDim; ++Y)
			{
				Types.Add(static_cast<uint8>((Terrain->Terrain[X * VertexDim + Y] >> 2) & 0x1f));
				HeightsCm.Add(RenderTerrainHeight(LandblockWord, X, Y, *Terrain));
			}
		}
		AcTerrainMeshRep::AppendSeaCarves(Types, HeightsCm, VertexDim,
			(bDat ? 24.0f : State().WorldCellSizeM) * AcToUe, OutCells);
	}
	return bCellsRead;
}

// SpawnTerrainGenerated's bOutPending (#8357): non-null lets a volcanic block fill its subdivided
// mesh descriptions on a worker; it returns null with *bOutPending set until they are ready, then
// spawns the actor on a later call. Null builds synchronously (the debug neighbourhood spawn).
// One generated block between its game-thread preparation and its actor: the geometry, control
// planes and (volcanic) subdivided mesh, and the mesh descriptions filled from them. A volcanic
// block's subdivided LOD0 took ~160 ms to fill (#8357), so a streamed one fills on a worker and
// the block spawns on a later tick; the worker reads and writes only this struct.
struct FAcPendingTerrainBuild
{
	AcTerrainMeshRep::FTerrainLandblockGeometry Geometry;
	TArray<FVector> SubPos;
	TArray<FVector> SubNrm;
	TArray<FVector2D> SubUV;
	TArray<FLinearColor> SubCol;
	TArray<int32> SubTris;
	bool bSubdividedLava = false;
	bool bHasSplatControl = false;
	bool bPadded = false;
	int32 ControlPadding = 1;
	TArray<uint8> ThermalIdx;
	TArray<uint8> ThermalWt;
	int32 ThermalControlRes = 0;
	// Held alive by UAcWorldStreamer::PendingTerrainTextures while the build is pending.
	TObjectPtr<UTexture2D> IdxTex = nullptr;
	TObjectPtr<UTexture2D> WtTex = nullptr;
	AcTerrainMeshRep::FTerrainMeshDescriptions Descriptions;
	bool bDescriptionsFilled = false;
	TFuture<void> Fill;

	void FillDescriptions()
	{
		bDescriptionsFilled = AcTerrainMeshRep::PopulateTerrainMeshDescriptions(
			bSubdividedLava ? SubPos : Geometry.Positions,
			bSubdividedLava ? SubNrm : Geometry.Normals,
			bSubdividedLava ? SubUV : Geometry.UVs,
			bSubdividedLava ? SubCol : Geometry.Colors,
			bSubdividedLava ? SubTris : Geometry.Triangles,
			bSubdividedLava ? &Geometry : nullptr,
			bSubdividedLava ? 1.65f : 0.0f,
			Descriptions);
	}
};

// Drops the pending builds of blocks Keep no longer holds (null: every one, as terrain resets).
// A fill still running is handed to TerrainMeshRepTasks so teardown accounts for it; it writes
// only its own shared struct, which frees with the last reference.
void UAcWorldStreamer::PrunePendingTerrainBuilds(const TSet<uint32>* Keep)
{
	if (!Keep) { BakedTerrain->ControlPrefetch.Reset(); }
	for (auto It = State().PendingTerrainBuilds.CreateIterator(); It; ++It)
	{
		if (Keep && Keep->Contains(It.Key()))
		{
			continue;
		}
		if (FAcPendingTerrainBuild* Build = It.Value().Get())
		{
			PendingTerrainTextures.Remove(Build->IdxTex);
			PendingTerrainTextures.Remove(Build->WtTex);
			if (Build->Fill.IsValid() && !Build->Fill.IsReady())
			{
				State().TerrainMeshRepTasks.Add(MoveTemp(Build->Fill));
			}
		}
		It.RemoveCurrent();
	}
}

// Generate one landblock's terrain actor from the streamed blob: a transient UStaticMesh heightmesh
// (9x9 grid in the C=(x,-y,z)*100 frame, AC's per-cell diagonal split; issue #1015 -- a real static
// mesh so runtime DF/Lumen-card generation can cover terrain) + per-landblock idx/wt control
// textures + a per-landblock M_AcTerrainSplat MID -- parity with the imported-region path, world-wide.
AActor* UAcWorldStreamer::SpawnTerrainGenerated(uint32 LandblockWord, bool* bOutPending)
{
	if (bOutPending) { *bOutPending = false; }
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	const FAcLandblockTerrain* T = FindRenderTerrain(LandblockWord);
	const bool bDat = UsesDatOutdoorTerrain(LandblockWord);
	if (!World || !T || (!bDat && (State().WorldVertexDim <= 1 || State().WorldHeightTable.IsEmpty())))
	{
		return nullptr;
	}
	const int32 LbX = (LandblockWord >> 8) & 0xFF, LbY = LandblockWord & 0xFF;

	// Headless runs (-nullrhi smoke test, issue #1145) have no RHI: a transient UStaticMesh built
	// from mesh descriptions would try to initialize render resources, and the control textures,
	// splat MID and DF/card representation are all render-side work with no consumer.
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

	TSharedPtr<FAcPendingTerrainBuild> Build;
	if (bOutPending)
	{
		if (const TSharedPtr<FAcPendingTerrainBuild>* Pending = State().PendingTerrainBuilds.Find(LandblockWord))
		{
			if (!(*Pending)->Fill.IsReady())
			{
				*bOutPending = true;
				return nullptr;
			}
			Build = *Pending;
			// Its textures stay reachable through Build until the MID binds them (no GC runs here).
			State().PendingTerrainBuilds.Remove(LandblockWord);
			PendingTerrainTextures.Remove(Build->IdxTex);
			PendingTerrainTextures.Remove(Build->WtTex);
		}
	}
	const bool bPrepared = Build.IsValid();
	FAcStreamSplit Split(AcWorldStreamerPrivate::StreamProfileEnabled());
	if (!bPrepared)
	{
		Build = MakeShared<FAcPendingTerrainBuild>();
	}
	AcTerrainMeshRep::FTerrainLandblockGeometry& Geometry = Build->Geometry;
	bool& bHasSplatControl = Build->bHasSplatControl;
	bool& bPadded = Build->bPadded;
	int32& ControlPadding = Build->ControlPadding;
	TArray<uint8>& ThermalIdx = Build->ThermalIdx;
	TArray<uint8>& ThermalWt = Build->ThermalWt;
	int32& ThermalControlRes = Build->ThermalControlRes;
	bool& bSubdividedLava = Build->bSubdividedLava;

	if (!bPrepared)
	{
		// Issue #1015: the landblock is a transient UStaticMesh (fast build, CPU-accessible buffers),
		// not a UProceduralMeshComponent, so the runtime distance-field / Lumen-card generation can
		// cover terrain. Same geometry, same vertex-color signals, same collision profile.
		if (!BuildTerrainLandblockGeometry(LandblockWord, Geometry))
		{
			return nullptr;
		}
		Split.Mark(TEXT("geometry"));

		// Build control textures before the static mesh so volcanic lava subdivision can read the
		// exact baked control texels (including clipped landblocks and neighbor-blended lava cells).
		bHasSplatControl = UsesTerrainControl(LandblockWord);
		UTexture2D* IdxTex = nullptr;
		UTexture2D* WtTex = nullptr;
		const FAcVolcanicGroundEnvelope* VolcanicEnvelopeForSubdiv = bDat ? nullptr : FindVolcanicGroundEnvelope(LandblockWord);
		TArray<uint8> PaddedIdx;
		if (bHasSplatControl)
		{
			ControlPadding = GetTerrainControlPadding(LandblockWord);
			FAcTerrainControlPlanes Planes = BakedTerrain->ControlPrefetch.Take(
				LandblockWord, ControlPadding, VolcanicEnvelopeForSubdiv != nullptr);
			if (Planes.TextureSize > 0)
			{
				IdxTex = MakeControlTexture(Planes.TextureSize, Planes.IdxRgba.GetData(), 4, /*nearest*/ true);
				WtTex = MakeControlTexture(Planes.TextureSize, Planes.WtRgba.GetData(), 4, /*nearest*/ false);
				State().TerrainRoadPresence.Add(LandblockWord, Planes.bHasRoad);
				State().TerrainObsidianPresence.Add(LandblockWord, Planes.bShowsObsidian);
				bPadded = Planes.bPadded;
				ThermalIdx = MoveTemp(Planes.Idx);
				ThermalWt = MoveTemp(Planes.Wt);
				ThermalControlRes = Planes.Resolution;
				PaddedIdx = MoveTemp(Planes.PaddedIdx);
			}
		}

		Split.Mark(TEXT("control"));
		Build->IdxTex = IdxTex;
		Build->WtTex = WtTex;
		const bool bUsePaddedIdx = bPadded && !PaddedIdx.IsEmpty();
		bSubdividedLava = VolcanicEnvelopeForSubdiv != nullptr &&
			AcVolcanicLavaSubdivision::Build(
				LbX, LbY, State().WorldVertexDim, T->Terrain,
				bUsePaddedIdx ? PaddedIdx : ThermalIdx, ThermalControlRes,
				bUsePaddedIdx ? ControlPadding : 0,
				BakedTerrain ? BakedTerrain->GetControlBytesPerTexel() : 0,
				Geometry, Build->SubPos, Build->SubNrm, Build->SubUV, Build->SubCol, Build->SubTris);

		if (bSubdividedLava && bOutPending)
		{
			// The fill touches no UObject; the shared struct outlives a drop or teardown.
			Build->Fill = Async(EAsyncExecution::ThreadPool, [Build]() { Build->FillDescriptions(); });
			if (Build->IdxTex) { PendingTerrainTextures.Add(Build->IdxTex); }
			if (Build->WtTex) { PendingTerrainTextures.Add(Build->WtTex); }
			State().PendingTerrainBuilds.Add(LandblockWord, Build);
			*bOutPending = true;
			return nullptr;
		}
		Build->FillDescriptions();
		Split.Mark(TEXT("fill"));
	}
	UTexture2D* IdxTex = Build->IdxTex;
	UTexture2D* WtTex = Build->WtTex;

	FString MeshError = Build->Descriptions.Error;
	UStaticMesh* TerrainMesh = Build->bDescriptionsFilled
		? AcTerrainMeshRep::BuildTerrainStaticMeshFromDescriptions(
			this, Build->Descriptions, Assets ? Assets->GetTerrainRepeatCentimeters() : 0.0f, MeshError)
		: nullptr;
	if (TerrainMesh == nullptr)
	{
		UE_LOG(LogAcWorldStream, Warning, TEXT("terrain landblock 0x%04X static mesh build failed: %s"),
			LandblockWord, *MeshError);
		return nullptr;
	}
	Split.Mark(TEXT("mesh"));
	// The render data owns the geometry now.
	Build->Descriptions = AcTerrainMeshRep::FTerrainMeshDescriptions();

	const FVector Location = AcUtil::AcWorldToUe(FVector(LbX * AcLandblockMeters, LbY * AcLandblockMeters, 0.0f), World);
	FActorSpawnParameters Params; Params.ObjectFlags |= RF_Transient;
	AActor* Actor = World->SpawnActor<AActor>(AActor::StaticClass(), FTransform(FQuat::Identity, Location), Params);
	if (Actor == nullptr) { return nullptr; }
	UStaticMeshComponent* TerrainComponent = NewObject<UStaticMeshComponent>(Actor);
	TerrainComponent->ComponentTags.Add(AcWorldStreamerPrivate::TerrainSplatSurfaceTag);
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
	// Every ground material can displace its lava crust, and that offset is fixed in world space (zero off
	// lava): it never animates, so shadow pages the ground drew stay valid. Auto treats any vertex offset as
	// motion and redraws them every frame for each nearby shadowing light (#9007, #9677). A page kept across
	// the 80 m lava cutoff can hold the undisplaced shape until it is next redrawn; for this relief that is
	// not visible. Whatever changes the ground's cutout asks for a redraw (UAcWaterOwnershipService).
	TerrainComponent->ShadowCacheInvalidationBehavior = EShadowCacheInvalidationBehavior::Rigid;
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
	Split.Mark(TEXT("actor"));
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
		// An unreadable cell block builds the field with only its sea carved, under a key of its own:
		// valid, and replaced by the full key on a later visit that reads the cells.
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
	Split.Mark(TEXT("representation"));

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
			if (!State().bVolcanicAshClutterLoaded)
			{
				AcVolcanicAshClutter::LoadPrototypes(VolcanicAshClutterMeshes);
				State().bVolcanicAshClutterLoaded = true;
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

	Split.Mark(TEXT("material"));
	if (Split.GetTotalMs() > 0.0)
	{
		UE_LOG(LogAcWorldStream, Log, TEXT("[terrain-spawn] 0x%04X %.2fms%s"), LandblockWord, Split.GetTotalMs(), *Split.GetParts());
	}
	UE_LOG(LogAcWorldStream, Verbose, TEXT("generated terrain landblock 0x%04X at (%.0f,%.0f)"), LandblockWord, Location.X, Location.Y);
	return Actor;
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
				State().TerrainObsidianPresence.FindRef(LandblockWord)), Actor);
		if (MID)
		{
			BindSeaExposure(*MID);
			if (SnowAccumulationTexture)
			{
				BindSnowAccumulation(*MID);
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
				// Settled seasonal snow (ADR 0062) fails the same way: bare, never snowing under an unseen roof.
				MID->SetScalarParameterValue(TEXT("SeasonCoverValid"), 0.0f);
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
			MID->SetVectorParameterValue(TEXT("AutumnOpen"), AcAutumnGround::OpenCorners(LbX, LbY));
			if (const FAcLandblockTerrain* Terrain = FindRenderTerrain(LandblockWord))
			{
				MID->SetVectorParameterValue(TEXT("WoodlandWest"), AcAutumnGround::WoodlandColumns(Terrain->Terrain, 0));
				MID->SetVectorParameterValue(TEXT("WoodlandCenter"), AcAutumnGround::WoodlandColumns(Terrain->Terrain, 3));
				MID->SetVectorParameterValue(TEXT("WoodlandEast"), AcAutumnGround::WoodlandColumns(Terrain->Terrain, 6));
			}
			// #8111: the block's Spring aridity corners (SW, SE, NW, NE), which the splat reads bilinearly.
			const double AridM = AcSpringAridity::BlockMeters;
			MID->SetVectorParameterValue(TEXT("SpringArid"), FLinearColor(
				SampleSpringAridity(LbX * AridM, LbY * AridM), SampleSpringAridity((LbX + 1) * AridM, LbY * AridM),
				SampleSpringAridity(LbX * AridM, (LbY + 1) * AridM),
				SampleSpringAridity((LbX + 1) * AridM, (LbY + 1) * AridM)));
			MID->SetVectorParameterValue(TEXT("SpringAridOrigin"),
				FLinearColor(static_cast<float>(LbX), static_cast<float>(LbY), 0.0f, 0.0f));
			// #8155: the block's Winter shelter corners, read the same way (the origin is shared).
			MID->SetVectorParameterValue(TEXT("WinterShelter"), FLinearColor(
				SampleWinterShelter(LbX * AridM, LbY * AridM), SampleWinterShelter((LbX + 1) * AridM, LbY * AridM),
				SampleWinterShelter(LbX * AridM, (LbY + 1) * AridM),
				SampleWinterShelter((LbX + 1) * AridM, (LbY + 1) * AridM)));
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
	if (World == nullptr || PlayerController == nullptr || State().WorldVertexDim <= 1)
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
		for (const TPair<uint32, TWeakObjectPtr<AActor>>& Pair : State().TerrainActors)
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
	const FAcLandblockTerrain* Terrain = State().WorldTerrain.Find(Word);
	if (Terrain == nullptr)
	{
		UE_LOG(LogAcWorldStream, Warning, TEXT("ac.terrain.InspectSlope: no terrain record for 0x%04X"), Word);
		return;
	}

	const int32 CD = State().WorldVertexDim - 1;
	const float LocalX = AcX - LbX * AcLandblockMeters;
	const float LocalY = AcY - LbY * AcLandblockMeters;
	const int32 CellX = FMath::Clamp(FMath::FloorToInt(LocalX / State().WorldCellSizeM), 0, CD - 1);
	const int32 CellY = FMath::Clamp(FMath::FloorToInt(LocalY / State().WorldCellSizeM), 0, CD - 1);
	auto HeightCm = [&](int32 X, int32 Y)
	{
		int32 OwnerLbX, OwnerLbY, VertexX, VertexY;
		AcTerrainMath::AcNeighborVertex(
			LbX, LbY, X, Y, State().WorldVertexDim, OwnerLbX, OwnerLbY, VertexX, VertexY);
		const uint32 OwnerWord =
			(static_cast<uint32>(OwnerLbX) << 8) | static_cast<uint32>(OwnerLbY);
		const FAcLandblockTerrain* Owner = State().WorldTerrain.Find(OwnerWord);
		if (Owner == nullptr)
		{
			Owner = Terrain;
			VertexX = FMath::Clamp(X, 0, CD);
			VertexY = FMath::Clamp(Y, 0, CD);
		}
		return State().WorldHeightTable[Owner->Height[VertexX * State().WorldVertexDim + VertexY]] * AcToUe;
	};
	const float LL = HeightCm(CellX, CellY);
	const float LR = HeightCm(CellX + 1, CellY);
	const float TL = HeightCm(CellX, CellY + 1);
	const float TR = HeightCm(CellX + 1, CellY + 1);
	const float CS = State().WorldCellSizeM * AcToUe;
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
	const float U = FMath::Clamp(LocalX / State().WorldCellSizeM - CellX, 0.0f, 1.0f);
	const float V = FMath::Clamp(LocalY / State().WorldCellSizeM - CellY, 0.0f, 1.0f);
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

uint32 UAcWorldStreamer::GetOriginalViewSurfaceCode(uint32 LandblockWord, int32 X, int32 Y, int32 Step) const
{
	const FAcLandblockTerrain* Terrain = FindRenderTerrain(LandblockWord);
	const int32 Dimension = State().WorldVertexDim > 1 ? State().WorldVertexDim : 9;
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
	const int32 VertexDim = State().WorldVertexDim > 1 ? State().WorldVertexDim : 9;
	const int32 CellDim = VertexDim - 1;
	const float CellSize = State().WorldCellSizeM > 0.0f ? State().WorldCellSizeM : 24.0f;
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
	// The split triangle the terrain mesh draws for this cell (BuildTerrainLandblockGeometry). A bilinear blend
	// stood up to a quarter of the cell's twist off it: 1.9 m on a steep Holtburg cell (#8214).
	OutHeightCm = AcTerrainMath::AcTriangleInterpolate(
		AcTerrainMath::AcSplitDir(LbX, LbY, CellX, CellY), U, V, LL, LR, TL, TR);
	return true;
}

void UAcWorldStreamer::DebugSpawnNeighborhood(uint32 CenterWord, int32 Radius)
{
	if (State().WorldTerrain.Num() == 0 || State().WorldHeightTable.Num() == 0)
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
			if (State().TerrainActors.Contains(W)) { continue; }
			if (AActor* A = SpawnTerrainGenerated(W))
			{
				AddTerrainActorEntry(W, A);
				State().TerrainStreamGenerations.Add(W, AllocateTerrainStreamGeneration());
				++Spawned;
			}
		}
	}
	UE_LOG(LogAcWorldStream, Log, TEXT("TerrainProofSpawn: 0x%04X radius %d -> %d terrain actors"),
		CenterWord, R, Spawned);
}

void UAcWorldStreamer::DebugClearGeneratedTerrain()
{
	for (TPair<uint32, TWeakObjectPtr<AActor>>& P : State().TerrainActors)
	{
		if (P.Value.IsValid()) { P.Value->Destroy(); }
	}
	ClearTerrainActorEntries();
	State().TerrainStreamGenerations.Empty();
	WaterOwnership->ResetResources();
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

AActor* UAcWorldStreamer::SpawnTerrain(uint32 LandblockWord, bool* bOutDefinitiveAssetFailure,
	int32 PlayerLandblock)
{
	if (bOutDefinitiveAssetFailure) { *bOutDefinitiveAssetFailure = false; }
	// Prefer the full-world generated heightmesh (ADR 0003); fall back to an imported region mesh if the
	// terrain blob isn't present (or lacks this landblock).
	const bool bHasGeneratedTerrain = FindRenderTerrain(LandblockWord) != nullptr;
	if (bHasGeneratedTerrain)
	{
		bool bPending = false;
		if (AActor* Gen = SpawnTerrainGenerated(LandblockWord, &bPending))
		{
			Gen->Tags.AddUnique(TEXT("AcTerrainSurface"));
			if (PlayerLandblock >= 0 && !UsesDatOutdoors(LandblockWord) && Assets &&
				Assets->GetRequestedWorldArtTerrainRendition() == 2)
			{
				if (UAcRegionalScenerySubsystem* Regional = Gen->GetWorld() ? Gen->GetWorld()->GetSubsystem<UAcRegionalScenerySubsystem>() : nullptr)
				{
					Regional->DeferOuterTerrainVisibilityIfPending(LandblockWord, *Gen, static_cast<uint32>(PlayerLandblock));
				}
			}
			return Gen;
		}
		if (bPending)
		{
			return nullptr;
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
