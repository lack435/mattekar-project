#pragma once

#include "CoreMinimal.h"

class UMaterialInterface;
class UStaticMesh;
struct FMeshDescription;
namespace AcHoltburgDetailMesh
{
	struct FRenderData;
}

struct FAcRuntimeStaticMeshSection
{
	uint32 SurfaceId = 0;
	uint32 FirstIndex = 0;
	uint32 IndexCount = 0;
	/** Prepare carries it into the render data (AcRuntimeContentCachePrivate::ApplyOwnLightShadowPolicy). */
	bool bCastShadow = true;
};

struct FAcRuntimeStaticMeshVertex
{
	FVector3f Position;
	FVector3f Normal;
	FVector2f Uv;
};

struct FAcRuntimeStaticMeshData
{
	TArray<FAcRuntimeStaticMeshSection> Sections;
	TArray<FAcRuntimeStaticMeshVertex> Vertices;
	TArray<uint32> Indices;
};

/** One level of detail of a runtime-built mesh: its data, one material per section, and the screen size
 *  (UE's bounds-sphere measure) below which it draws. LOD0's screen size is ignored. */
struct FAcRuntimeStaticMeshLod
{
	const FAcRuntimeStaticMeshData* Data = nullptr;
	TArray<UMaterialInterface*> Materials;
	float ScreenSize = 1.0f;
};

class FAcRuntimeStaticMesh
{
public:
	static bool Decode(
		const TArray<uint8>& Payload, FAcRuntimeStaticMeshData& Out, FString& OutError);
	/**
	 * Outer for a runtime fast-built UStaticMesh. Chaos runtime-cooks a body setup only when
	 * its outer chain reaches a GAME world (BodySetup.cpp IsRuntime), and a cooked build has no
	 * DDC to cook through instead. A transient-package mesh therefore builds, passes
	 * GetPhysicsTriMeshData, and still ends with an empty trimesh: no camera, weather, or
	 * audio-occlusion collision in the packaged player (issue #1155). The editor cooks through
	 * the DDC regardless, which is why it never showed.
	 *
	 * Owner is the object that will hold the mesh (a domain, the world streamer, a component):
	 * the mesh is outered to ITS world when that is a game world, so the mesh lives and dies
	 * with the world that references it (never a different PIE world's). A non-game (editor)
	 * world yields the transient package, so PIE world duplication never copies mesh caches.
	 * Owner == nullptr is reserved for ownerless diagnostics (editor console proofs) and falls
	 * back to the first game world in GEngine's world contexts.
	 */
	static UObject* RuntimeMeshOuter(const UObject* Owner);
	static UStaticMesh* CreateTransient(
		const UObject* Owner, const FAcRuntimeStaticMeshData& Data,
		UMaterialInterface* Material, FString& OutError);
	static UStaticMesh* CreateTransient(
		const UObject* Owner, const FAcRuntimeStaticMeshData& Data,
		TConstArrayView<UMaterialInterface*> Materials, FString& OutError, bool bUseFullPrecisionUVs = false);
	/**
	 * A mesh with one LOD per entry. Material slots run LOD by LOD in section order, so LOD0's slots keep
	 * the single-LOD indices and names; a later LOD's slot names carry an "lod<N>_" prefix. Screen sizes
	 * must fall strictly from LOD to LOD, between 0 and 1.
	 */
	static UStaticMesh* CreateTransient(
		const UObject* Owner, TConstArrayView<FAcRuntimeStaticMeshLod> Lods, FString& OutError,
		bool bUseFullPrecisionUVs = false);
	/**
	 * Any thread: the slow part of making Data's mesh, for CreatePrepared. One big structure took the game thread
	 * 50 ms and its collision another 28 (#9650). False on data CreateTransient would refuse.
	 */
	static bool Prepare(const FAcRuntimeStaticMeshData& Data, bool bUseFullPrecisionUVs, AcHoltburgDetailMesh::FRenderData& OutRenderData);
	/** Game thread: the mesh CreateTransient makes, from what Prepare built. One material per section. */
	static UStaticMesh* CreatePrepared(const UObject* Owner, AcHoltburgDetailMesh::FRenderData&& RenderData,
		TConstArrayView<FAcRuntimeStaticMeshSection> Sections, TConstArrayView<UMaterialInterface*> Materials, FString& OutError);
	/** Any thread: LodIndex's mesh description as CreateTransient builds it (the authored normals and UVs,
	 *  MikkTSpace tangents), polygon group N for section N, named for its slot (SlotName). */
	static void BuildDescription(const FAcRuntimeStaticMeshData& Data, int32 LodIndex, FMeshDescription& OutDescription);
	/** The name of the slot section SurfaceId of LodIndex binds: surface_0x..., lod<N>_surface_0x... below LOD0. */
	static FName SlotName(int32 LodIndex, uint32 SurfaceId);
};
