#pragma once

#include "AcHoltburgDetailMesh.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Math/Box.h"
#include "Math/Color.h"
#include "Math/Transform.h"
#include "MattekarMeshRepresentation.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "MeshDescription.h"
#include "Templates/UniquePtr.h"

class FAcRuntimeContentArchive;
class FCardRepresentationData;
class FDistanceFieldVolumeData;
class UStaticMesh;

// Terrain runtime mesh representation (issue #1015 / ADR 0041): the transient UStaticMesh
// fast-build for one landblock's terrain heightmesh and the DF/card build for it. Implementation
// and rationale in AcWorldStreamerTerrainMeshRep.cpp; the async pipeline (kick, drain, attach)
// lives on UAcWorldStreamer, and the meshrep precompute walker (issue #1182) drives the same
// build synchronously so the shipped cache carries the runtime's exact hashes.
namespace AcTerrainMeshRep
{
	// One landblock's terrain geometry as UAcWorldStreamer::BuildTerrainLandblockGeometry
	// produces it. Positions/Normals/UVs/Colors/Triangles are what renders (the grid, or the
	// building-clipped triangles); GridPositions/GridNormals are the full 9x9 grid either way.
	struct FTerrainLandblockGeometry
	{
		TArray<FVector> Positions;
		TArray<FVector> Normals;
		TArray<FVector2D> UVs;
		TArray<FLinearColor> Colors;
		TArray<int32> Triangles;
		TArray<FVector> GridPositions;
		TArray<FVector> GridNormals;
		bool bClipped = false;
	};

	// The representation-build input (positions + triangle list) copied out of a block's
	// geometry: what KickTerrainMeshRepresentation receives and the disk-cache hash covers.
	void CopyRepresentationGeometry(const FTerrainLandblockGeometry& Geometry,
		TArray<FVector3f>& OutPositions, TArray<uint32>& OutIndices);

	// One of the landblock's EnvCells, placed in the terrain mesh's frame (C = (x,-y,z) * 100 from
	// the landblock origin), for the distance field to carve out (#4021).
	struct FTerrainCarveCell
	{
		uint32 ShapeKey = 0;
		FTransform3f Placement = FTransform3f::Identity;
		// Open sea (AppendSeaCarves): this box itself, with no cell shape.
		FBox3f Bounds = FBox3f(ForceInit);
	};

	// Open the slab under the sea (#9489). Wave troughs dip below the terrain's flat sheet, so a reflection ray
	// that Lumen starts there began inside the solid slab and hit the sheet's bright copy from underneath.
	// Types and HeightsCm are the block's vertices, [X * VertexDim + Y]. Takes level cells whose four corners are
	// all sea; a trough never forms in another cell (#1118).
	void AppendSeaCarves(TConstArrayView<uint8> Types, TConstArrayView<float> HeightsCm, int32 VertexDim, float CellCm,
		TArray<FTerrainCarveCell>& OutCells);

	// The carve boxes for a landblock's cells: each cell shape's mesh bounds, read from the runtime
	// EnvCell archive and kept per shape for the session, placed by its cell frame. A shape the
	// archive does not hold carves nothing. Callable off the game thread.
	void ResolveCarveBoxes(const FAcRuntimeContentArchive* Archive, TConstArrayView<FTerrainCarveCell> Cells,
		TArray<MattekarMeshRepresentation::FCarveBox>& OutBoxes);

	// ac.TerrainDistanceFieldResolutionScale, clamped to the builder's accepted range.
	float GetTerrainDistanceFieldResolutionScale();

	// One block's finished representations.
	struct FTerrainRepresentationBuild
	{
		// Out-of-line special members: the TUniquePtr members hold forward-declared engine
		// types, so the destructor must be instantiated where those types are complete.
		FTerrainRepresentationBuild();
		~FTerrainRepresentationBuild();
		TUniquePtr<FDistanceFieldVolumeData> DistanceField;
		TUniquePtr<FCardRepresentationData> Cards;
		bool bDistanceFieldFromDisk = false;
		bool bCardsFromDisk = false;
		// The disk-cache key (0 while the disk cache is off), and whether the store of a
		// freshly generated part failed (the walker fails the item; the runtime ignores it).
		uint64 GeometryHash = 0;
		bool bStoreFailed = false;
		// The time each part took to generate; 0 when it came from the disk.
		double DistanceFieldSeconds = 0.0;
		double CardSeconds = 0.0;
	};

	// Build one landblock's distance field and Lumen cards from its representation geometry:
	// the ADR 0041 s4 disk tier first, then embree for whatever is still missing (the DF from
	// the closed slab less the carve boxes, the cards from the open sheet), then store the union.
	// Callable off the game thread. Null outputs mean the part was not wanted, or its build failed.
	void BuildTerrainRepresentation(
		const TArray<FVector3f>& Positions, const TArray<uint32>& Indices,
		TConstArrayView<MattekarMeshRepresentation::FCarveBox> CarveBoxes,
		float DistanceFieldResolutionScale, bool bWantDistanceField, bool bWantCards,
		FTerrainRepresentationBuild& Out);

	// A block's mesh descriptions, filled off the game thread (#8357): the subdivided lava LOD0 of a
	// volcanic block took ~160 ms to fill on the game thread. The static mesh is then built from
	// them on the game thread, or over render data prepared from them on the same worker (#9989).
	struct FTerrainMeshDescriptions
	{
		FMeshDescription Lod0;
		FMeshDescription Lod1;
		bool bHasLod1 = false;
		float Lod1ScreenSize = 0.0f;
		/** Cells drawn as a second section, slot "terrain_quiet" (AcQuietVolcanicGround); set before filling. */
		uint64 QuietCells = 0;
		FString Error;
		AcHoltburgDetailMesh::FRenderData Prepared;
	};

	// Thread-safe: touches no UObject. CoarseLod1 and Lod1ScreenSize as BuildTerrainStaticMesh.
	bool PopulateTerrainMeshDescriptions(
		const TArray<FVector>& Positions,
		const TArray<FVector>& Normals,
		const TArray<FVector2D>& UVs,
		const TArray<FLinearColor>& Colors,
		const TArray<int32>& Triangles,
		const FTerrainLandblockGeometry* CoarseLod1,
		float Lod1ScreenSize,
		FTerrainMeshDescriptions& Out);

	// A worker's last step for filled descriptions: their render data, graphics buffers and collision body, which
	// took the game thread another ~190 ms for a subdivided lava block. The descriptions are emptied into it.
	void PrepareTerrainRenderData(FTerrainMeshDescriptions& InOut);

	// Game thread: the static mesh BuildTerrainStaticMesh makes, from descriptions already filled or the render
	// data prepared from them, which it takes.
	UStaticMesh* BuildTerrainStaticMeshFromDescriptions(
		const UObject* Owner,
		FTerrainMeshDescriptions& In,
		float ProjectedRepeatCentimeters,
		FString& OutError);

	// Owner: the world streamer (or any object whose outer chain reaches the owning world); the
	// mesh is outered to that world so Chaos runtime-cooks its collision in cooked builds.
	// ProjectedRepeatCentimeters: the world-projected splat's texture repeat, which sets the slot's
	// streaming density (UAcAssetLibrary::GetTerrainRepeatCentimeters); 0 measures the mesh UVs.
	UStaticMesh* BuildTerrainStaticMesh(
		const UObject* Owner,
		const TArray<FVector>& Positions,
		const TArray<FVector>& Normals,
		const TArray<FVector2D>& UVs,
		const TArray<FLinearColor>& Colors,
		const TArray<int32>& Triangles,
		float ProjectedRepeatCentimeters,
		FString& OutError,
		const FTerrainLandblockGeometry* CoarseLod1 = nullptr,
		float Lod1ScreenSize = 0.0f);
}
