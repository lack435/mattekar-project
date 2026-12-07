#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"

class UStaticMesh;

/**
 * Issue #2804: a saved authored mesh under /Game/Mattekar/Rendition must provide the body
 * the follow camera traces: render triangles or an explicit simple-as-complex core. At run time
 * AcUtil::PrepareCameraBody preserves that core, otherwise uses complex-as-simple and two-sided.
 * A cooked build cannot cook collision on demand: if the asset leaves its camera body out, it passes through in a
 * packaged game while the editor (which cooks through the DDC) looks fine. One rule, shared by the
 * save-time validator and the save hook that applies the collision LOD (#3891).
 */
namespace AcAuthoredMeshCollision
{
	/** A saved authored mesh the rule governs: anything under /Game/Mattekar/Rendition. */
	bool IsInScope(FStringView PackagePath);
	/** Empty when the mesh provides a camera-query body from its wanted collision LOD; otherwise why not. */
	FString Check(const UStaticMesh& Mesh);
	/**
	 * Issue #3510: the LOD a mesh should cook its triangle body from. That body is a second cooked copy of
	 * the collision LOD (~40% of a big building's package), and camera, weather, audio and picking queries
	 * answer as well from a coarser LOD. The deepest LOD that keeps a twentieth of LOD0's triangles (never a
	 * distant bake, whose section distant_bake.py saves without collision), never finer than Current; a mesh
	 * under 10,000 triangles keeps Current. #4807 lowered the
	 * share from a fifth: many buildings' coarsest LOD keeps 20-30%, so a fifth left their LOD0-sized bodies
	 * (Chaos trimesh is about 92 bytes a triangle, 300 MB in a town). The mesh
	 * overload counts only collision-enabled sections, so a LOD that would cook nothing never qualifies.
	 */
	int32 WantedCollisionLod(TConstArrayView<int32> TrianglesPerLod, int32 Current);
	int32 WantedCollisionLod(const UStaticMesh& Mesh);
	/**
	 * The triangles each LOD would cook into the body: only sections with collision enabled (the editor's
	 * section info map, as UStaticMesh::ContainsPhysicsTriMeshData reads it), so the rule never picks a LOD
	 * that cooks nothing.
	 */
	TArray<int32> CollisionTrianglesPerLod(const UStaticMesh& Mesh);
	/**
	 * Issue #3891: sets the mesh's collision LOD to WantedCollisionLod and rebuilds its body; true when it
	 * changed. Saving an in-scope mesh in the editor runs it (AcBridgeCommandletsModule), so a rebuild that
	 * recreates a mesh at LOD 0 cannot save it there, whichever importer wrote it.
	 */
	bool ApplyWantedCollisionLod(UStaticMesh& Mesh);
	/**
	 * Issue #4807: Mattekar has no navigation system (the AC client moves everything), yet a static mesh keeps
	 * navigation data by default, so every saved mesh carried a UNavCollision: about 160 MB in a packaged town.
	 * Anything under /Game/Mattekar is in scope, the RuntimeContent masters included.
	 */
	bool IsInNavigationScope(FStringView PackagePath);
	/** Drops the mesh's navigation data; true when it had any. Saving an in-scope mesh runs it. */
	bool ClearNavigationData(UStaticMesh& Mesh);
}
