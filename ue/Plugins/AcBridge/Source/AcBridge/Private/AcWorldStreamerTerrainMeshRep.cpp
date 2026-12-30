// ============================================================================
// Terrain runtime mesh representation (issue #1015 / ADR 0041).
//
// Generated terrain landblocks were UProceduralMeshComponents, which carry no distance-field or
// Lumen-card render data, so terrain -- most of every outdoor frame -- stayed dark to Lumen. This
// file gives the streamer (1) a transient UStaticMesh fast-build for the terrain heightmesh
// (vertex colors carry the puddle/runoff signals the splat material reads), and (2) an async
// distance-field / Lumen-card pipeline: the embree build runs on a background task (first-ever
// visit only -- later visits load the ADR 0041 s4 disk cache), and the completed representation is
// attached on the game thread with a render-state recreate so the refreshed scene proxy registers
// it with the Lumen scene. Everything below the static-mesh build is inert while the default-off
// generation cvars (ac.RuntimeDistanceFields / ac.RuntimeLumenCards) are off.
// ============================================================================

#include "AcWorldStreamerTerrainMeshRep.h"

#include "AcQuietVolcanicGround.h"

#include "AcAssetLibrary.h"
#include "AcDistanceFieldRebuild.h"
#include "AcDryGround.h"
#include "AcGroundCards.h"
#include "AcMeshTextureDensity.h"
#include "AcRegionalScenery.h"
#include "AcRuntimeContentArchive.h"
#include "AcRuntimeStaticMesh.h"
#include "AcTerrainMeshRepQueue.h"

#include "AcWorldStreamer.h"
#include "AcWorldStreamerState.h"
#include "AcBridgeLog.h"
#include "MattekarMeshRepresentation.h"

#include "Async/Async.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/StaticMeshComponent.h"
#include "DistanceFieldAtlas.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "HAL/CriticalSection.h"
#include "HAL/IConsoleManager.h"
#include "MeshCardBuild.h"
#include "MeshDescription.h"
#include "MeshUVChannelInfo.h"
#include "PhysicsEngine/BodySetup.h"
#include "StaticMeshAttributes.h"
#include "StaticMeshResources.h"

FAcTerrainMeshRepResult::FAcTerrainMeshRepResult() = default;
FAcTerrainMeshRepResult::~FAcTerrainMeshRepResult() = default;
AcTerrainMeshRep::FTerrainRepresentationBuild::FTerrainRepresentationBuild() = default;
AcTerrainMeshRep::FTerrainRepresentationBuild::~FTerrainRepresentationBuild() = default;

namespace
{
	// How many completed terrain representations to attach per tick. Each attach recreates one
	// component's render state; bounding it keeps a login burst (dozens of blocks finishing close
	// together) from spiking a single frame.
	constexpr int32 MaxTerrainMeshRepAttachesPerTick = 8;

	// Terrain distance-field resolution scale. NOTE: a 192m landblock sheet is resolution-CAPPED,
	// not density-limited -- its desired voxel count is far above the per-mesh maximum
	// (r.DistanceFields.MaxPerMeshResolution/2 for scale <= 1), so values in (0, 1] all land on
	// the same capped grid and this knob only bites when the scale is raised above 1 (which also
	// doubles the builder's cap) or the per-mesh maximum is changed. Kept as the tuning lever the
	// ADR 0041 s5/s6 passes will want; hash-relevant, so changing it orphans cached terrain
	// entries and regenerates on next visit. At the default cap a block
	// takes 0.5 to 1.3 s, 3 to 5 s with many building cuts (one i9-14900K core, #10415), on the
	// background pool and on the first-ever visit only (ADR 0041 s4 disk cache).
	TAutoConsoleVariable<float> CVarTerrainDistanceFieldResolutionScale(
		TEXT("ac.TerrainDistanceFieldResolutionScale"),
		0.5f,
		TEXT("Issue #1015. DistanceFieldResolutionScale for runtime terrain landblock meshes.\n")
		TEXT("Values <= 1 share the same per-mesh resolution cap; > 1 doubles the cap."),
		ECVF_Default);

	// ADR 0041 s5 water-under-the-remaster finding: terrain built as an open as-if-two-sided
	// sheet NEVER composites into the GLOBAL distance field (Lumen reflections trace only that
	// field, so every outdoor reflection ray escaped to the sky), while closed/volumetric
	// runtime meshes composite fine. Close the DF INPUT into a solid slab -- the heightsheet
	// plus a rim skirt (one quad per boundary edge, following the sheet's winding) and a flat
	// bottom below the lowest vertex -- and build it as a normal SIGNED field. DF-input only:
	// the rendered mesh and the Lumen-card build keep the authored open sheet.
	void BuildClosedTerrainDfArrays(
		const TArray<FVector3f>& SheetPositions, const TArray<uint32>& SheetIndices,
		TArray<FVector3f>& OutPositions, TArray<uint32>& OutIndices)
	{
		OutPositions = SheetPositions;
		OutIndices = SheetIndices;
		if (SheetPositions.IsEmpty() || SheetIndices.Num() < 3)
		{
			return;
		}

		FVector3f BoundsMin = SheetPositions[0];
		FVector3f BoundsMax = SheetPositions[0];
		for (const FVector3f& Position : SheetPositions)
		{
			BoundsMin = FVector3f::Min(BoundsMin, Position);
			BoundsMax = FVector3f::Max(BoundsMax, Position);
		}
		// Deep enough that the bottom face sits well outside the surface band; shallow enough
		// not to inflate the (max-extent-normalized) DF volume resolution meaningfully.
		const float BottomZ = BoundsMin.Z - 400.0f;

		// The clipped (building-cut) terrain path emits unindexed triangle SOUP -- one unique
		// vertex per triangle corner -- so index-keyed edge pairing would classify EVERY edge
		// as boundary and hang coincident opposite-wound skirt walls under each interior edge:
		// an unstable input for the signed field's sign vote (embree's first-hit tie-break
		// between coincident walls is unspecified). Weld indices by quantized position (1 mm)
		// first; edge classification and skirt emission run on the welded topology, while the
		// sheet triangles themselves stay verbatim (the surface needs no shared indices).
		TArray<uint32> Canonical;
		Canonical.SetNumUninitialized(SheetPositions.Num());
		{
			TMap<FIntVector, uint32> FirstIndexForCell;
			FirstIndexForCell.Reserve(SheetPositions.Num());
			for (int32 Index = 0; Index < SheetPositions.Num(); ++Index)
			{
				const FVector3f& Position = SheetPositions[Index];
				const FIntVector Cell(
					FMath::RoundToInt(Position.X * 10.0f),
					FMath::RoundToInt(Position.Y * 10.0f),
					FMath::RoundToInt(Position.Z * 10.0f));
				if (const uint32* Existing = FirstIndexForCell.Find(Cell))
				{
					Canonical[Index] = *Existing;
				}
				else
				{
					const uint32 IndexU32 = static_cast<uint32>(Index);
					FirstIndexForCell.Add(Cell, IndexU32);
					Canonical[Index] = IndexU32;
				}
			}
		}

		// Directed boundary edges: an edge whose reverse never appears bounds the sheet. Each
		// directed edge remembers the third vertex of the triangle that owns it: that vertex
		// lies on the slab side of the edge, and the skirt below the edge is oriented away
		// from it. Orienting by winding alone (the earlier rule) faced the outer skirts inward
		// and the building-footprint hole skirts into the slab, so every voxel inside a
		// footprint saw back-faces on all sides within the trace band and voted solid: the
		// smooth mound that rose to waist height inside every Holtburg shop (2026-09-15).
		TMap<uint64, uint32> DirectedEdgeThirdVertex;
		DirectedEdgeThirdVertex.Reserve(SheetIndices.Num());
		auto EdgeKey = [](uint32 A, uint32 B)
		{
			return (static_cast<uint64>(A) << 32) | static_cast<uint64>(B);
		};
		for (int32 Index = 0; Index + 2 < SheetIndices.Num(); Index += 3)
		{
			const uint32 A = Canonical[static_cast<int32>(SheetIndices[Index])];
			const uint32 B = Canonical[static_cast<int32>(SheetIndices[Index + 1])];
			const uint32 C = Canonical[static_cast<int32>(SheetIndices[Index + 2])];
			if (A == B || B == C || C == A)
			{
				continue; // degenerate after welding; no real edge to classify
			}
			DirectedEdgeThirdVertex.Add(EdgeKey(A, B), C);
			DirectedEdgeThirdVertex.Add(EdgeKey(B, C), A);
			DirectedEdgeThirdVertex.Add(EdgeKey(C, A), B);
		}
		// The engine's face-normal convention ((V1-V2)x(V0-V2), the sign the signed-field
		// vote reads through FEmbreeRay::GetHitNormal); a face is emitted flipped when that
		// normal points toward the slab-side reference instead of away from it.
		auto EmitFacingAway = [&OutIndices, &OutPositions](
			uint32 V0, uint32 V1, uint32 V2, const FVector3f& Reference)
		{
			const FVector3f Normal = FVector3f::CrossProduct(
				OutPositions[static_cast<int32>(V1)] - OutPositions[static_cast<int32>(V2)],
				OutPositions[static_cast<int32>(V0)] - OutPositions[static_cast<int32>(V2)]);
			const FVector3f Center = (OutPositions[static_cast<int32>(V0)] +
				OutPositions[static_cast<int32>(V1)] + OutPositions[static_cast<int32>(V2)]) / 3.0f;
			if (FVector3f::DotProduct(Normal, Reference - Center) > 0.0f)
			{
				OutIndices.Append({ V0, V2, V1 });
			}
			else
			{
				OutIndices.Append({ V0, V1, V2 });
			}
		};
		// Skirt: for each boundary edge A->B, drop A and B to the bottom plane and emit the
		// two triangles of the quad facing away from the owning triangle's third vertex.
		TMap<uint32, uint32> BottomVertexForRim;
		auto BottomVertex = [&OutPositions, &BottomVertexForRim, BottomZ](uint32 RimVertex)
		{
			if (const uint32* Existing = BottomVertexForRim.Find(RimVertex))
			{
				return *Existing;
			}
			const FVector3f Rim = OutPositions[static_cast<int32>(RimVertex)];
			const uint32 NewIndex = static_cast<uint32>(
				OutPositions.Add(FVector3f(Rim.X, Rim.Y, BottomZ)));
			BottomVertexForRim.Add(RimVertex, NewIndex);
			return NewIndex;
		};
		for (const TPair<uint64, uint32>& Edge : DirectedEdgeThirdVertex)
		{
			const uint32 A = static_cast<uint32>(Edge.Key >> 32);
			const uint32 B = static_cast<uint32>(Edge.Key & 0xffffffffu);
			if (DirectedEdgeThirdVertex.Contains(EdgeKey(B, A)))
			{
				continue; // interior edge
			}
			const uint32 BottomA = BottomVertex(A);
			const uint32 BottomB = BottomVertex(B);
			// The slab side of this edge, in the plane of the skirt's height: the owning
			// triangle's third vertex, dropped to the skirt's mid-height so the test is purely
			// horizontal.
			FVector3f Reference = OutPositions[static_cast<int32>(Edge.Value)];
			Reference.Z = (OutPositions[static_cast<int32>(A)].Z + BottomZ) * 0.5f;
			EmitFacingAway(A, B, BottomB, Reference);
			EmitFacingAway(A, BottomB, BottomA, Reference);
		}
		// Bottom cap: two triangles over the XY bounds at the bottom plane, facing down and
		// away from the slab above it. The vote is a back-face fraction, not a parity, so the
		// cap's facing is not free: an up-facing cap under a footprint hole shows its back to
		// every voxel above it.
		const uint32 CapBase = static_cast<uint32>(OutPositions.Num());
		OutPositions.Add(FVector3f(BoundsMin.X, BoundsMin.Y, BottomZ));
		OutPositions.Add(FVector3f(BoundsMax.X, BoundsMin.Y, BottomZ));
		OutPositions.Add(FVector3f(BoundsMax.X, BoundsMax.Y, BottomZ));
		OutPositions.Add(FVector3f(BoundsMin.X, BoundsMax.Y, BottomZ));
		const FVector3f CapReference(
			(BoundsMin.X + BoundsMax.X) * 0.5f, (BoundsMin.Y + BoundsMax.Y) * 0.5f, BottomZ + 100.0f);
		EmitFacingAway(CapBase, CapBase + 2, CapBase + 1, CapReference);
		EmitFacingAway(CapBase, CapBase + 3, CapBase + 2, CapReference);
	}
}

namespace AcTerrainMeshRep
{
	void CopyRepresentationGeometry(const FTerrainLandblockGeometry& Geometry,
		TArray<FVector3f>& OutPositions, TArray<uint32>& OutIndices)
	{
		OutPositions.Reset(Geometry.Positions.Num());
		for (const FVector& Position : Geometry.Positions)
		{
			OutPositions.Add(FVector3f(Position));
		}
		OutIndices.Reset(Geometry.Triangles.Num());
		for (const int32 Index : Geometry.Triangles)
		{
			OutIndices.Add(static_cast<uint32>(Index));
		}
	}

	void AppendSeaCarves(TConstArrayView<uint8> Types, TConstArrayView<float> HeightsCm, int32 VertexDim, float CellCm,
		TArray<FTerrainCarveCell>& OutCells)
	{
		// Below the deepest trough (AcWaterDomainInternal.h's open-water recipe), and above the slab's own floor.
		constexpr float DepthCm = 250.0f;
		// A box's own faces read as surface, so it reaches well past the water's top and the block's edge.
		constexpr float OverreachCm = 1000.0f;
		const int32 Side = VertexDim - 1;
		if (Side <= 0 || Types.Num() != VertexDim * VertexDim || HeightsCm.Num() != Types.Num())
		{
			return;
		}
		// A cell's sheet height, or NotSea.
		constexpr float NotSea = TNumericLimits<float>::Max();
		TArray<float> Level;
		Level.Init(NotSea, Side * Side);
		for (int32 X = 0; X < Side; ++X)
		{
			for (int32 Y = 0; Y < Side; ++Y)
			{
				const int32 Corners[4] = {X * VertexDim + Y, X * VertexDim + Y + 1,
					(X + 1) * VertexDim + Y, (X + 1) * VertexDim + Y + 1};
				bool bOpenSea = true;
				for (const int32 Corner : Corners)
				{
					bOpenSea &= Types[Corner] >= 0x12 && Types[Corner] <= 0x14 &&
						HeightsCm[Corner] == HeightsCm[Corners[0]];
				}
				if (bOpenSea)
				{
					Level[X * Side + Y] = HeightsCm[Corners[0]];
				}
			}
		}
		auto IsLevelRow = [&Level, Side](int32 X, int32 MinY, int32 MaxY, float Height)
		{
			for (int32 Y = MinY; Y <= MaxY; ++Y)
			{
				if (X < 0 || X >= Side || Level[X * Side + Y] != Height) { return false; }
			}
			return true;
		};
		auto IsLevelColumn = [&Level, Side](int32 Y, int32 MinX, int32 MaxX, float Height)
		{
			for (int32 X = MinX; X <= MaxX; ++X)
			{
				if (Y < 0 || Y >= Side || Level[X * Side + Y] != Height) { return false; }
			}
			return true;
		};
		// Every rectangle of sea that cannot grow. They overlap, where boxes that only touch would leave a wall.
		for (int32 MinX = 0; MinX < Side; ++MinX)
		{
			for (int32 MinY = 0; MinY < Side; ++MinY)
			{
				const float Height = Level[MinX * Side + MinY];
				if (Height == NotSea) { continue; }
				for (int32 MaxY = MinY; MaxY < Side && IsLevelRow(MinX, MinY, MaxY, Height); ++MaxY)
				{
					if (IsLevelRow(MinX - 1, MinY, MaxY, Height)) { continue; }
					int32 MaxX = MinX;
					while (IsLevelRow(MaxX + 1, MinY, MaxY, Height)) { ++MaxX; }
					if (IsLevelColumn(MinY - 1, MinX, MaxX, Height) || IsLevelColumn(MaxY + 1, MinX, MaxX, Height))
					{
						continue;
					}
					// The mesh's Y runs south from the block's origin, the grid's north.
					FTerrainCarveCell& Carve = OutCells.AddDefaulted_GetRef();
					Carve.Bounds = FBox3f(
						FVector3f(MinX * CellCm - (MinX == 0 ? OverreachCm : 0.0f),
							-(MaxY + 1) * CellCm - (MaxY + 1 == Side ? OverreachCm : 0.0f), Height - DepthCm),
						FVector3f((MaxX + 1) * CellCm + (MaxX + 1 == Side ? OverreachCm : 0.0f),
							-MinY * CellCm + (MinY == 0 ? OverreachCm : 0.0f), Height + OverreachCm));
				}
			}
		}
	}

	void ResolveCarveBoxes(const FAcRuntimeContentArchive* Archive, TConstArrayView<FTerrainCarveCell> Cells,
		TArray<MattekarMeshRepresentation::FCarveBox>& OutBoxes)
	{
		OutBoxes.Reset();
		for (const FTerrainCarveCell& Cell : Cells)
		{
			if (Cell.Bounds.IsValid)
			{
				MattekarMeshRepresentation::FCarveBox& Box = OutBoxes.AddDefaulted_GetRef();
				Box.Center = Cell.Bounds.GetCenter();
				Box.HalfExtent = Cell.Bounds.GetExtent();
			}
		}
		if (!Archive || OutBoxes.Num() == Cells.Num())
		{
			return;
		}
		// One decode per shape per session: most landblocks reuse a few room shapes, and a warm
		// disk cache still needs the boxes to form its key. An invalid box records a shape the
		// archive cannot supply.
		static FCriticalSection BoundsLock;
		static TMap<uint32, FBox3f> ShapeBounds;
		static TStaticArray<uint8, 32> BoundsArchive;
		{
			FScopeLock Lock(&BoundsLock);
			if (BoundsArchive != Archive->GetSourceIdentity())
			{
				ShapeBounds.Reset();
				BoundsArchive = Archive->GetSourceIdentity();
			}
		}
		for (const FTerrainCarveCell& Cell : Cells)
		{
			if (Cell.Bounds.IsValid)
			{
				continue; // open sea, added above
			}
			FBox3f Bounds(ForceInit);
			bool bKnown = false;
			{
				FScopeLock Lock(&BoundsLock);
				if (const FBox3f* Found = ShapeBounds.Find(Cell.ShapeKey))
				{
					Bounds = *Found;
					bKnown = true;
				}
			}
			if (!bKnown)
			{
				TArray<uint8> Payload;
				FAcRuntimeStaticMeshData Mesh;
				FString Error;
				if (Archive->Read(EAcRuntimeContentKind::StaticMesh, Cell.ShapeKey, 0, Payload, Error) &&
					FAcRuntimeStaticMesh::Decode(Payload, Mesh, Error))
				{
					for (const FAcRuntimeStaticMeshVertex& Vertex : Mesh.Vertices)
					{
						Bounds += Vertex.Position;
					}
				}
				FScopeLock Lock(&BoundsLock);
				ShapeBounds.Add(Cell.ShapeKey, Bounds);
			}
			if (!Bounds.IsValid)
			{
				continue;
			}
			MattekarMeshRepresentation::FCarveBox& Box = OutBoxes.AddDefaulted_GetRef();
			Box.Center = Cell.Placement.TransformPosition(Bounds.GetCenter());
			Box.HalfExtent = Bounds.GetExtent();
			Box.Rotation = Cell.Placement.GetRotation();
		}
	}

	float GetTerrainDistanceFieldResolutionScale()
	{
		return FMath::Clamp(
			CVarTerrainDistanceFieldResolutionScale.GetValueOnAnyThread(), 0.05f, 4.0f);
	}

	void BuildTerrainRepresentation(
		const TArray<FVector3f>& Positions, const TArray<uint32>& Indices,
		TConstArrayView<MattekarMeshRepresentation::FCarveBox> CarveBoxes,
		float DistanceFieldResolutionScale, bool bWantDistanceField, bool bWantCards,
		FTerrainRepresentationBuild& Out)
	{
		if (MattekarMeshRepresentation::AreRepresentationBuildsStoppedForExit())
		{
			return; // #7307: a build still queued at exit stores nothing
		}
		// Lumen cards keep the authored open sheet with the corpus-wide as-if-two-sided
		// projection (terrain-verified since #1015); ONLY the distance field builds from the
		// closed slab so it composites into the global distance field (see
		// BuildClosedTerrainDfArrays).
		MattekarMeshRepresentation::FRuntimeMeshGeometry Geometry;
		Geometry.Positions = Positions;
		Geometry.Indices = Indices;
		Geometry.bGenerateAsIfTwoSided = true;
		// A two-sided build emits one full-extent box card per direction, so the heightsheet
		// would also carry a card facing straight DOWN: 512 texels of surface cache per block
		// (a sixth of the block's atlas cost) that no Lumen ray needs: the closed-slab distance
		// field below keeps rays off the sheet's underside, and where the field is carved open, under
		// the sea (#9489) or for a basement, it has no surface at the sheet to stop a ray. Drop the card (issue #1177).
		// The four side cards stay: they only cover surfels that actually face sideways, so a flat
		// block gets none and a caldera wall keeps its cliff coverage.
		Geometry.CardDirectionMask = static_cast<uint8>(
			MattekarMeshRepresentation::CardDirectionsAll & ~MattekarMeshRepresentation::CardDirectionNegZ);
		// Open space inside the closed slab: the landblock's EnvCells (#4021) and its sea (#9489). Only the field
		// reads them; they enter the shared key, so a carved block regenerates once.
		Geometry.CarveBoxes = CarveBoxes;

		const bool bDiskCache = MattekarMeshRepresentation::IsMeshRepresentationDiskCacheEnabled();
		uint64 GeometryHash = 0;
		if (bDiskCache)
		{
			// Keyed on the SOURCE sheet (the closed slab is derived deterministically from it)
			// plus the slab derivation's revision, so a changed slab regenerates only terrain.
			Geometry.ClosedSlabRevision = 2;
			GeometryHash = MattekarMeshRepresentation::ComputeMeshRepresentationHash(
				Geometry, DistanceFieldResolutionScale);
			Out.GeometryHash = GeometryHash;
			TUniquePtr<FDistanceFieldVolumeData> DiskDistanceField;
			TUniquePtr<FCardRepresentationData> DiskCards;
			if (bWantDistanceField)
			{
				DiskDistanceField = MakeUnique<FDistanceFieldVolumeData>();
			}
			if (bWantCards)
			{
				DiskCards = MakeUnique<FCardRepresentationData>();
			}
			const MattekarMeshRepresentation::FMeshRepDiskCacheLoad Loaded =
				MattekarMeshRepresentation::LoadMeshRepresentationFromDisk(
					GeometryHash, DiskDistanceField.Get(), DiskCards.Get());
			if (Loaded.bDistanceField)
			{
				Out.DistanceField = MoveTemp(DiskDistanceField);
				Out.bDistanceFieldFromDisk = true;
			}
			if (Loaded.bCards)
			{
				Out.Cards = MoveTemp(DiskCards);
				Out.bCardsFromDisk = true;
			}
		}

		bool bGeneratedAnything = false;
		if (bWantDistanceField && !Out.bDistanceFieldFromDisk)
		{
			// Slab construction only when the field actually generates: on the warm-cache
			// steady state (the common case) the disk hit above makes it dead work.
			TArray<FVector3f> ClosedPositions;
			TArray<uint32> ClosedIndices;
			BuildClosedTerrainDfArrays(Positions, Indices, ClosedPositions, ClosedIndices);
			MattekarMeshRepresentation::FRuntimeMeshGeometry DfGeometry;
			DfGeometry.Positions = MoveTemp(ClosedPositions);
			DfGeometry.Indices = MoveTemp(ClosedIndices);
			DfGeometry.bGenerateAsIfTwoSided = false;
			DfGeometry.CarveBoxes = CarveBoxes;
			Out.DistanceField = MakeUnique<FDistanceFieldVolumeData>();
			const MattekarMeshRepresentation::FDistanceFieldResult DfResult =
				MattekarMeshRepresentation::GenerateStaticMeshDistanceField(
					DfGeometry, DistanceFieldResolutionScale, *Out.DistanceField);
			if (!DfResult.bGenerated)
			{
				Out.DistanceField.Reset();
			}
			Out.DistanceFieldSeconds = DfResult.BuildSeconds;
			bGeneratedAnything |= DfResult.bGenerated;
		}
		if (bWantCards && !Out.bCardsFromDisk)
		{
			Out.Cards = MakeUnique<FCardRepresentationData>();
			const MattekarMeshRepresentation::FMeshCardResult CardResult =
				MattekarMeshRepresentation::GenerateStaticMeshCards(Geometry, *Out.Cards);
			if (!CardResult.bGenerated)
			{
				Out.Cards.Reset();
			}
			Out.CardSeconds = CardResult.BuildSeconds;
			bGeneratedAnything |= CardResult.bGenerated;
		}
		if (bDiskCache && bGeneratedAnything)
		{
			Out.bStoreFailed = !MattekarMeshRepresentation::StoreMeshRepresentationToDisk(
				GeometryHash, Out.DistanceField.Get(), Out.Cards.Get());
		}
		if (Out.DistanceField.IsValid())
		{
			MattekarMeshRepresentation::KeepCreasesOpen(*Out.DistanceField, Positions, Indices);
			MattekarMeshRepresentation::CompactDistanceFieldInMemory(*Out.DistanceField); // after the store above
		}
	}

	// Build one landblock's terrain heightmesh as a transient UStaticMesh. Follows
	// FAcRuntimeStaticMesh::CreateTransient (fast build, CPU-accessible buffers, complex-as-simple
	// collision) with two terrain-specific differences: per-vertex colors (the splat material's
	// puddle/runoff signals, previously carried by the PMC section) and a single material slot.
	static bool PopulateTerrainMeshDescription(
		const TArray<FVector>& Positions,
		const TArray<FVector>& Normals,
		const TArray<FVector2D>& UVs,
		const TArray<FLinearColor>& Colors,
		const TArray<int32>& Triangles,
		uint64 QuietCells,
		FMeshDescription& OutDescription,
		FString& OutError)
	{
		if (Positions.Num() < 3 || Triangles.Num() < 3 || Triangles.Num() % 3 != 0 ||
			Normals.Num() != Positions.Num() || UVs.Num() != Positions.Num() ||
			Colors.Num() != Positions.Num())
		{
			OutError = TEXT("terrain static mesh input arrays are inconsistent");
			return false;
		}

		FStaticMeshAttributes Attributes(OutDescription);
		Attributes.Register();
		auto OutPositions = Attributes.GetVertexPositions();
		auto OutNormals = Attributes.GetVertexInstanceNormals();
		auto OutTangents = Attributes.GetVertexInstanceTangents();
		auto OutBinormalSigns = Attributes.GetVertexInstanceBinormalSigns();
		auto OutColors = Attributes.GetVertexInstanceColors();
		auto OutUvs = Attributes.GetVertexInstanceUVs();
		auto OutSlotNames = Attributes.GetPolygonGroupMaterialSlotNames();
		OutUvs.SetNumChannels(1);
		OutDescription.ReserveNewVertices(Positions.Num());
		OutDescription.ReserveNewVertexInstances(Triangles.Num());
		OutDescription.ReserveNewTriangles(Triangles.Num() / 3);

		TArray<FVertexID> VertexIds;
		VertexIds.Reserve(Positions.Num());
		for (const FVector& Position : Positions)
		{
			const FVertexID VertexId = OutDescription.CreateVertex();
			OutPositions[VertexId] = FVector3f(Position);
			VertexIds.Add(VertexId);
		}
		const FPolygonGroupID Group = OutDescription.CreatePolygonGroup();
		OutSlotNames[Group] = TEXT("terrain");
		FPolygonGroupID QuietGroup = Group;
		if (QuietCells != 0)
		{
			QuietGroup = OutDescription.CreatePolygonGroup();
			OutSlotNames[QuietGroup] = TEXT("terrain_quiet");
		}

		for (int32 Offset = 0; Offset + 2 < Triangles.Num(); Offset += 3)
		{
			TArray<FVertexInstanceID, TFixedAllocator<3>> Triangle;
			bool bDegenerate = false;
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				const int32 Index = Triangles[Offset + Corner];
				if (!Positions.IsValidIndex(Index))
				{
					OutError = TEXT("terrain static mesh triangle index is out of bounds");
					return false;
				}
				if (Corner > 0 && (Index == Triangles[Offset] ||
					(Corner == 2 && Index == Triangles[Offset + 1])))
				{
					bDegenerate = true;
				}
			}
			if (bDegenerate)
			{
				continue;
			}
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				const int32 Index = Triangles[Offset + Corner];
				const FVertexInstanceID Instance =
					OutDescription.CreateVertexInstance(VertexIds[Index]);
				const FVector3f Normal = FVector3f(Normals[Index]);
				OutNormals[Instance] = Normal;
				// Continuous East-pointing tangent projected onto the surface tangent plane so
				// neither gentle slopes nor steep N/S cliffs hit an axis-switch seam (#7686);
				// fall back only at the true degeneracy (literally vertical E/W face Normal = +-X).
				const FVector3f EastAxis(1.0f, 0.0f, 0.0f);
				FVector3f Tangent = EastAxis - Normal * FVector3f::DotProduct(EastAxis, Normal);
				if (!Tangent.Normalize(1e-4f))
				{
					Tangent = FVector3f::CrossProduct(FVector3f(0.0f, 1.0f, 0.0f), Normal).GetSafeNormal();
				}
				OutTangents[Instance] = Tangent;
				OutBinormalSigns[Instance] = 1.0f;
				// Color-buffer parity with the replaced PMC path: the PMC quantized these signal
				// colors LINEARLY (ToFColor(false)), while BuildFromMeshDescription sRGB-encodes
				// (ToFColor(true)). Quantize linearly here and pass the value back through UE's
				// exact sRGB byte->linear table, so the build's sRGB re-encode round-trips to the
				// identical bytes the splat material always received.
				const FLinearColor PreEncoded(Colors[Index].ToFColor(/*bSRGB*/ false));
				OutColors[Instance] = FVector4f(
					PreEncoded.R, PreEncoded.G, PreEncoded.B, PreEncoded.A);
				OutUvs.Set(Instance, 0, FVector2f(UVs[Index]));
				Triangle.Add(Instance);
			}
			const FVector2D Centroid = (UVs[Triangles[Offset]] + UVs[Triangles[Offset + 1]] + UVs[Triangles[Offset + 2]]) / 3.0;
			OutDescription.CreateTriangle(
				AcQuietVolcanicGround::Contains(QuietCells, Centroid) ? QuietGroup : Group, Triangle);
		}
		if (OutDescription.Triangles().Num() == 0)
		{
			OutError = TEXT("terrain static mesh has no valid triangles");
			return false;
		}
		return true;
	}

	bool PopulateTerrainMeshDescriptions(
		const TArray<FVector>& Positions,
		const TArray<FVector>& Normals,
		const TArray<FVector2D>& UVs,
		const TArray<FLinearColor>& Colors,
		const TArray<int32>& Triangles,
		const FTerrainLandblockGeometry* CoarseLod1,
		float Lod1ScreenSize,
		FTerrainMeshDescriptions& Out)
	{
		Out.Error.Reset();
		Out.bHasLod1 = false;
		Out.Lod1ScreenSize = Lod1ScreenSize;
		if (!PopulateTerrainMeshDescription(Positions, Normals, UVs, Colors, Triangles, Out.QuietCells, Out.Lod0, Out.Error))
		{
			return false;
		}
		Out.bHasLod1 = CoarseLod1 != nullptr && Lod1ScreenSize > 0.0f &&
			PopulateTerrainMeshDescription(
				CoarseLod1->Positions, CoarseLod1->Normals, CoarseLod1->UVs,
				CoarseLod1->Colors, CoarseLod1->Triangles, Out.QuietCells, Out.Lod1, Out.Error);
		return true;
	}

	UStaticMesh* BuildTerrainStaticMesh(
		const UObject* Owner,
		const TArray<FVector>& Positions,
		const TArray<FVector>& Normals,
		const TArray<FVector2D>& UVs,
		const TArray<FLinearColor>& Colors,
		const TArray<int32>& Triangles,
		float ProjectedRepeatCentimeters,
		FString& OutError,
		const FTerrainLandblockGeometry* CoarseLod1,
		float Lod1ScreenSize)
	{
		FTerrainMeshDescriptions Descriptions;
		if (!PopulateTerrainMeshDescriptions(Positions, Normals, UVs, Colors, Triangles, CoarseLod1, Lod1ScreenSize,
				Descriptions))
		{
			OutError = Descriptions.Error;
			return nullptr;
		}
		return BuildTerrainStaticMeshFromDescriptions(Owner, Descriptions, ProjectedRepeatCentimeters, OutError);
	}

	void PrepareTerrainRenderData(FTerrainMeshDescriptions& InOut)
	{
		TArray<const FMeshDescription*, TInlineAllocator<2>> Levels{&InOut.Lod0};
		if (InOut.bHasLod1) { Levels.Add(&InOut.Lod1); }
		AcHoltburgDetailMesh::FRenderData Prepared = AcHoltburgDetailMesh::BuildRenderData(Levels, InOut.QuietCells != 0 ? 2 : 1);
		if (!Prepared.IsValid()) { return; } // the game thread builds from the descriptions instead
		if (InOut.bHasLod1)
		{
			Prepared.Mesh->ScreenSize[0] = FPerPlatformFloat(2.0f);
			Prepared.Mesh->ScreenSize[1] = FPerPlatformFloat(InOut.Lod1ScreenSize);
		}
		AcHoltburgDetailMesh::CookCollision(Prepared, Levels.Num() - 1);
		AcHoltburgDetailMesh::UploadBuffers(Prepared);
		InOut.Prepared = MoveTemp(Prepared);
		InOut.Lod0 = FMeshDescription();
		InOut.Lod1 = FMeshDescription();
	}

	static UStaticMesh* CreatePreparedTerrainMesh(const UObject* Owner, FTerrainMeshDescriptions& In, float ProjectedRepeatCentimeters)
	{
		if (ProjectedRepeatCentimeters > 0.0f)
		{
			for (FMeshUVChannelInfo& Density : In.Prepared.UVChannels)
			{
				Density = AcMeshTextureDensity::Projected(ProjectedRepeatCentimeters);
			}
		}
		UMaterialInterface* const NoMaterials[] = {nullptr, nullptr}; // the component wears the block's own splat
		const FName SlotNames[] = {TEXT("terrain"), TEXT("terrain_quiet")};
		const int32 SlotCount = In.QuietCells != 0 ? 2 : 1;
		UStaticMesh* const Mesh = AcHoltburgDetailMesh::Create(FAcRuntimeStaticMesh::RuntimeMeshOuter(Owner), MoveTemp(In.Prepared),
			MakeArrayView(NoMaterials, SlotCount), /*bRayTracing=*/true, MakeArrayView(SlotNames, SlotCount));
		if (Mesh)
		{
			Mesh->LODForCollision = In.bHasLod1 ? 1 : 0;
			Mesh->GetBodySetup()->CollisionTraceFlag = CTF_UseComplexAsSimple;
			Mesh->GetBodySetup()->bDoubleSidedGeometry = true;
		}
		return Mesh;
	}

	UStaticMesh* BuildTerrainStaticMeshFromDescriptions(
		const UObject* Owner,
		FTerrainMeshDescriptions& In,
		float ProjectedRepeatCentimeters,
		FString& OutError)
	{
		OutError.Reset();
		if (In.Prepared.IsValid())
		{
			UStaticMesh* const Prepared = CreatePreparedTerrainMesh(Owner, In, ProjectedRepeatCentimeters);
			if (!Prepared) { OutError = TEXT("terrain static mesh could not take its prepared render data"); }
			return Prepared;
		}
		const FMeshDescription& Description = In.Lod0;
		const bool bHasLod1 = In.bHasLod1;
		const float Lod1ScreenSize = In.Lod1ScreenSize;
		// Outer = the owner's game world (FAcRuntimeStaticMesh::RuntimeMeshOuter): a
		// transient-package mesh never runtime-cooks its trimesh in a cooked build, so the
		// packaged player would have no terrain collision (issue #1155).
		UStaticMesh* Mesh = NewObject<UStaticMesh>(
			FAcRuntimeStaticMesh::RuntimeMeshOuter(Owner), NAME_None, RF_Transient);
		FStaticMaterial StaticMaterial(nullptr, TEXT("terrain"));
		// A cooked build never measures texture density; a placeholder here streamed the splat's
		// authored ground layers at their lowest mips (#3671).
		if (ProjectedRepeatCentimeters > 0.0f)
		{
			StaticMaterial.UVChannelData = AcMeshTextureDensity::Projected(ProjectedRepeatCentimeters);
		}
		else
		{
			float WeightedDensity = 0.0f;
			float Weight = 0.0f;
			AcMeshTextureDensity::Accumulate(Description, INDEX_NONE, WeightedDensity, Weight);
			StaticMaterial.UVChannelData = AcMeshTextureDensity::Measured(WeightedDensity, Weight);
		}
		if (In.QuietCells != 0)
		{
			FStaticMaterial QuietMaterial = StaticMaterial;
			QuietMaterial.MaterialSlotName = TEXT("terrain_quiet");
			QuietMaterial.ImportedMaterialSlotName = TEXT("terrain_quiet");
			Mesh->GetStaticMaterials().Add(MoveTemp(StaticMaterial));
			Mesh->GetStaticMaterials().Add(MoveTemp(QuietMaterial));
		}
		else
		{
			Mesh->GetStaticMaterials().Add(MoveTemp(StaticMaterial));
		}

		UStaticMesh::FBuildMeshDescriptionsParams Params;
		Params.bMarkPackageDirty = false;
		Params.bBuildSimpleCollision = false;
		Params.bCommitMeshDescription = false;
		Params.bFastBuild = true;
		// CPU-readable buffers: Chaos cooks the complex trimesh (camera/weather collision),
		// and the DF/card task hashes it.
		Params.bAllowCpuAccess = true;
		// The asset flag is a separate check: in a cooked build GetPhysicsTriMeshData refuses a
		// mesh whose UStaticMesh::bAllowCPUAccess is clear before it ever looks at the index
		// buffer, and the editor skips that branch entirely (issue #1155). Without this the
		// packaged player has no terrain collision for the camera, weather, or audio occlusion.
		Mesh->bAllowCPUAccess = true;
		if (bHasLod1)
		{
			// Cook camera/weather collision from the lightweight 128-tri LOD1 instead of the
			// subdivided lava LOD0 so stream-in collision cooking stays instant.
			Mesh->LODForCollision = 1;
		}
		TArray<const FMeshDescription*> Descriptions;
		Descriptions.Add(&Description);
		if (bHasLod1)
		{
			Descriptions.Add(&In.Lod1);
		}
		if (!Mesh->BuildFromMeshDescriptions(Descriptions, Params) ||
			Mesh->GetRenderData() == nullptr || Mesh->GetRenderData()->LODResources.IsEmpty())
		{
			OutError = TEXT("terrain static mesh fast build failed");
			return nullptr;
		}
		if (bHasLod1 && Mesh->GetRenderData()->LODResources.Num() >= 2)
		{
			Mesh->GetRenderData()->ScreenSize[0] = FPerPlatformFloat(2.0f);
			Mesh->GetRenderData()->ScreenSize[1] = FPerPlatformFloat(Lod1ScreenSize);
		}
		UBodySetup* BodySetup = Mesh->GetBodySetup();
		if (BodySetup == nullptr)
		{
			OutError = TEXT("terrain static mesh body setup is missing");
			return nullptr;
		}
		BodySetup->CollisionTraceFlag = CTF_UseComplexAsSimple;
		BodySetup->bDoubleSidedGeometry = true;
		return Mesh;
	}
}

void UAcWorldStreamer::KickTerrainMeshRepresentation(uint32 LandblockWord,
	UStaticMeshComponent* Component, UStaticMesh* Mesh,
	TArray<FVector3f>&& Positions, TArray<uint32>&& Indices,
	TArray<AcTerrainMeshRep::FTerrainCarveCell>&& CarveCells)
{
	// Sampled once on the game thread (the domain pattern) so a mid-flight cvar toggle cannot
	// split one block's build across states.
	const bool bWantDistanceField =
		MattekarMeshRepresentation::IsRuntimeDistanceFieldGenerationEnabled();
	const bool bWantCards = MattekarMeshRepresentation::IsRuntimeLumenCardGenerationEnabled();
	if ((!bWantDistanceField && !bWantCards) || !State().TerrainMeshRepCompleted.IsValid() ||
		!State().TerrainMeshRepCancellation.IsValid() || !State().TerrainMeshRepWaiting.IsValid() ||
		Component == nullptr || Mesh == nullptr ||
		Positions.Num() < 3 || Indices.Num() < 3)
	{
		return;
	}
	TSharedPtr<TQueue<TUniquePtr<FAcTerrainMeshRepResult>, EQueueMode::Mpsc>, ESPMode::ThreadSafe>
		Queue = State().TerrainMeshRepCompleted;
	TSharedPtr<TAtomic<bool>, ESPMode::ThreadSafe> Cancellation = State().TerrainMeshRepCancellation;
	TWeakObjectPtr<UStaticMeshComponent> WeakComponent = Component;
	TWeakObjectPtr<UStaticMesh> WeakMesh = Mesh;
	const float DistanceFieldResolutionScale =
		AcTerrainMeshRep::GetTerrainDistanceFieldResolutionScale();
	TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe> EnvCellArchive =
		Assets ? Assets->GetRuntimeEnvCellArchive() : nullptr;
	// On the shared representation pool, never the engine's general thread pool (issue #1181):
	// that pool is FIFO and shared with the content cache's decode workers, so a cold-cache
	// login's 225 multi-second terrain builds queued there held every landblock's buildings,
	// scenery and EnvCells behind a minutes-long backlog while the terrain itself drew at once.
	// The task takes the waiting block nearest the player when it starts, not this one (#9500).
	State().TerrainMeshRepWaiting->Add(LandblockWord,
		[Queue, Cancellation, LandblockWord, WeakComponent, WeakMesh, bWantDistanceField, bWantCards,
			DistanceFieldResolutionScale, EnvCellArchive,
			Positions = MoveTemp(Positions), Indices = MoveTemp(Indices),
			CarveCells = MoveTemp(CarveCells)]() mutable
	{
		if (Cancellation->Load())
		{
			return; // the streamer is gone; nothing to attach to and the disk cache is untouched
		}
		const double StartSeconds = FPlatformTime::Seconds();
		TUniquePtr<FAcTerrainMeshRepResult> Result = MakeUnique<FAcTerrainMeshRepResult>();
		Result->LandblockWord = LandblockWord;
		Result->Component = WeakComponent;
		Result->Mesh = WeakMesh;
		// The build itself is shared with the precompute walker (issue #1182), so a shipped
		// cache entry and a live build are the same bytes under the same hash.
		TArray<MattekarMeshRepresentation::FCarveBox> CarveBoxes;
		AcTerrainMeshRep::ResolveCarveBoxes(EnvCellArchive.Get(), CarveCells, CarveBoxes);
		AcTerrainMeshRep::FTerrainRepresentationBuild Build;
		AcTerrainMeshRep::BuildTerrainRepresentation(Positions, Indices, CarveBoxes,
			DistanceFieldResolutionScale, bWantDistanceField, bWantCards, Build);
		Result->DistanceField = MoveTemp(Build.DistanceField);
		Result->Cards = MoveTemp(Build.Cards);
		Result->bDistanceFieldFromDisk = Build.bDistanceFieldFromDisk;
		Result->bCardsFromDisk = Build.bCardsFromDisk;
		Result->BuildSeconds = FPlatformTime::Seconds() - StartSeconds;
		Queue->Enqueue(MoveTemp(Result));
	});
	State().TerrainMeshRepTasks.Add(AsyncPool(MattekarMeshRepresentation::GetRepresentationBuildPool(),
		[Waiting = State().TerrainMeshRepWaiting]() { Waiting->RunNearest(); }));
}

uint64 UAcWorldStreamer::GetTerrainDistanceFieldBulkBytes(const AActor& Actor) const
{
	const UStaticMeshComponent* Component = Cast<UStaticMeshComponent>(Actor.GetRootComponent());
	const UStaticMesh* Mesh = Component ? Component->GetStaticMesh() : nullptr;
	if (!Mesh || Mesh->GetOuter() != FAcRuntimeStaticMesh::RuntimeMeshOuter(this))
	{
		return 0;
	}

	const FStaticMeshRenderData* RenderData = Mesh->GetRenderData();
	if (!RenderData || RenderData->LODResources.IsEmpty())
	{
		return 0;
	}

	const FDistanceFieldVolumeData* Field = RenderData->LODResources[0].DistanceFieldData;
	if (!Field)
	{
		return 0;
	}
	// The unpacked size, also for a field held compressed (#9608): the collection threshold uses it as the measure of how
	// much ground has gone, and everything else that stood on that ground goes in the same collection.
	uint64 StreamedBytes = 0;
	for (int32 MipIndex = 0; MipIndex < DistanceField::NumMips - 1; ++MipIndex)
	{
		StreamedBytes += Field->Mips[MipIndex].BulkSize;
	}
	return StreamedBytes;
}

static const APlayerCameraManager* FindCamera(const UWorld* World)
{
	const APlayerController* Controller = World ? World->GetFirstPlayerController() : nullptr;
	return Controller ? Controller->PlayerCameraManager.Get() : nullptr;
}

// Whether the global distance field reaches this block from the camera.
static bool IsInLumenRange(const UStaticMeshComponent& Component)
{
	const APlayerCameraManager* Camera = FindCamera(Component.GetWorld());
	return Camera && FAcGroundCards::FindDistanceSquared(Component, Camera->GetCameraLocation()) < FMath::Square(FAcGroundCards::RangeCm);
}

void UAcWorldStreamer::UpdateGroundCards()
{
	const UWorld* World = GetWorld();
	const APlayerCameraManager* Camera = FindCamera(World);
	UAcRegionalScenerySubsystem* Scenery = World ? World->GetSubsystem<UAcRegionalScenerySubsystem>() : nullptr;
	if (!Camera || !Scenery)
	{
		return;
	}
	TArray<UStaticMeshComponent*> Blocks;
	for (const TPair<uint32, TWeakObjectPtr<AActor>>& Pair : State().TerrainActors)
	{
		const AActor* Actor = Pair.Value.Get();
		UStaticMeshComponent* Block = Actor ? Cast<UStaticMeshComponent>(Actor->GetRootComponent()) : nullptr;
		// A block still waiting for its region's ground would ask for the native one's pipeline in vain.
		if (Block && !Block->bAffectDynamicIndirectLighting && !Scenery->IsGroundBindingPending(Pair.Key))
		{
			Blocks.Add(Block);
		}
	}
	Scenery->GetGroundCards().Update(Blocks, Camera->GetCameraLocation());
	Scenery->GetDryGround().Update(Camera->GetCameraLocation(), FPlatformTime::Seconds());
}

void UAcWorldStreamer::DrainTerrainMeshRepresentation()
{
	if (!State().TerrainMeshRepCompleted.IsValid())
	{
		return;
	}
	// Prune finished tasks so the tracking list does not grow across a session.
	State().TerrainMeshRepTasks.RemoveAll([](const TFuture<void>& Task) { return Task.IsReady(); });
	int32 Attached = 0;
	bool bAttachedNearby = false;
	TUniquePtr<FAcTerrainMeshRepResult> Result;
	while (Attached < MaxTerrainMeshRepAttachesPerTick &&
		State().TerrainMeshRepCompleted->Dequeue(Result))
	{
		if (!Result.IsValid() || (!Result->DistanceField.IsValid() && !Result->Cards.IsValid()))
		{
			continue;
		}
		UStaticMesh* Mesh = Result->Mesh.Get();
		if (Mesh == nullptr || Mesh->GetRenderData() == nullptr ||
			Mesh->GetRenderData()->LODResources.IsEmpty())
		{
			continue; // block despawned while the build ran; the disk cache keeps the work
		}
		// Attach like the runtime content cache does at commit: raw owning pointers on LOD0. The
		// live proxy captured null at creation and never re-reads these fields, so the game-thread
		// write is safe; the render-state recreate below makes the refreshed proxy register the
		// distance field and mesh cards with the Lumen scene.
		FStaticMeshLODResources& Lod = Mesh->GetRenderData()->LODResources[0];
		if (Result->DistanceField.IsValid())
		{
			delete Lod.DistanceFieldData;
			Lod.DistanceFieldData = Result->DistanceField.Release();
		}
		if (Result->Cards.IsValid())
		{
			delete Lod.CardRepresentationData;
			Lod.CardRepresentationData = Result->Cards.Release();
		}
		if (UStaticMeshComponent* Component = Result->Component.Get())
		{
			// It gets a new proxy here in any case, so a block whose ground is ready joins Lumen now.
			const UWorld* World = Component->GetWorld();
			UAcRegionalScenerySubsystem* Scenery = World ? World->GetSubsystem<UAcRegionalScenerySubsystem>() : nullptr;
			if (Scenery && Lod.CardRepresentationData && Scenery->GetGroundCards().IsReady(*Component))
			{
				Component->SetAffectDynamicIndirectLighting(true);
			}
			Component->MarkRenderStateDirty();
			// #9658: a first visit builds this block's field after the player arrived, so Lumen composes it coarse too.
			bAttachedNearby |= IsInLumenRange(*Component);
		}
		++Attached;
		// Per-block build timing is a diagnostic; the generators ship on, so keep it Verbose.
		// The per-direction card count (-x +x -y +y -z +z) is the surface-cache budget proof
		// for issue #1177: a heightsheet must never carry a -z card.
		int32 CardsPerDirection[6] = { 0, 0, 0, 0, 0, 0 };
		if (Lod.CardRepresentationData != nullptr)
		{
			for (const FLumenCardBuildData& Card : Lod.CardRepresentationData->MeshCardsBuildData.CardBuildData)
			{
				if (Card.AxisAlignedDirectionIndex < 6)
				{
					++CardsPerDirection[Card.AxisAlignedDirectionIndex];
				}
			}
		}
		UE_LOG(LogAcWorldStream, Verbose,
			TEXT("terrain meshrep 0x%04X: df=%d cards=%d [%d %d %d %d %d %d] %.3fs disk(df=%d cards=%d)"),
			Result->LandblockWord,
			Lod.DistanceFieldData != nullptr ? 1 : 0,
			Lod.CardRepresentationData != nullptr ? 1 : 0,
			CardsPerDirection[0], CardsPerDirection[1], CardsPerDirection[2],
			CardsPerDirection[3], CardsPerDirection[4], CardsPerDirection[5],
			Result->BuildSeconds,
			Result->bDistanceFieldFromDisk ? 1 : 0, Result->bCardsFromDisk ? 1 : 0);
	}
	if (bAttachedNearby)
	{
		AcDistanceFieldRebuild::RequestForLateField();
	}
}
