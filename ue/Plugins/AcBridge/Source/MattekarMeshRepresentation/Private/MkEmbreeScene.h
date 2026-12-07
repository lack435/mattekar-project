// Runtime distance-field prototype (issue #1009).
//
// Vendored + un-gated from the editor-only engine module
// engine/Engine/Source/Developer/MeshUtilities/Private/MeshRepresentationCommon.h.
// Everything is placed in namespace MattekarMeshRep (and helpers are static in the .cpp) so
// this Runtime module never collides with the stock MeshUtilities module's identically named
// embree symbols when both are linked into an editor build. See the handoff doc.

#pragma once

#include "CoreMinimal.h"
#include "DerivedMeshDataTaskUtils.h" // FSourceMeshDataForDerivedDataTask (Runtime/Engine)
#include "SceneTypes.h"               // EBlendMode

#if USE_EMBREE_MAJOR_VERSION >= 4
	#include <embree4/rtcore.h>
	#include <embree4/rtcore_ray.h>
#else
	#include <embree3/rtcore.h>
	#include <embree3/rtcore_ray.h>
#endif

struct FStaticMeshLODResources;

DECLARE_LOG_CATEGORY_EXTERN(LogMattekarMeshRep, Log, All);

namespace MattekarMeshRep
{

// Copied verbatim from FSignedDistanceFieldBuildSectionData (MeshUtilities.h): the per-section
// flags the embree filter consults. We author one opaque, DF-lit section for a runtime mesh.
struct FSignedDistanceFieldBuildSectionData
{
	EBlendMode BlendMode = BLEND_Opaque;
	bool bTwoSided = false;
	bool bAffectDistanceFieldLighting = true;
};

// Minimal runtime form of FMeshDataForDerivedDataTask (MeshUtilities.h) -- the Nanite Parts/Nodes
// members are dropped (r.Nanite.ProjectEnabled=0; runtime corpus meshes are never Nanite).
struct FMeshDataForDerivedDataTask
{
	const FSourceMeshDataForDerivedDataTask* SourceMeshData = nullptr;
	const FStaticMeshLODResources* LODModel = nullptr;
	TConstArrayView<FSignedDistanceFieldBuildSectionData> SectionData;
	FBoxSphereBounds3f Bounds;
};

struct FEmbreeTriangleDesc
{
	int16 ElementIndex;

	bool IsTwoSided() const
	{
		// MaterialIndex on the build triangles was set to 1 if two-sided, or 0 if one-sided
		return ElementIndex == 1;
	}
};

struct FEmbreeGeometryAsset
{
	TArray<uint32> IndexArray;
	TArray<FVector3f> VertexArray;
	TArray<FEmbreeTriangleDesc> TriangleDescs;

	uint32 NumVertices = 0;
	uint32 NumTriangles = 0;

	uint32 SectionNumTwoSidedTriangles = 0;
	uint32 SectionNumTriangles = 0;

	RTCScene Scene = nullptr;
};

struct FEmbreeGeometry
{
	const FEmbreeGeometryAsset* Asset = nullptr;
	uint32 GeometryId = RTC_INVALID_GEOMETRY_ID;
};

class FEmbreeScene
{
public:
	const FEmbreeGeometryAsset* AddGeometryAsset(
		const FSourceMeshDataForDerivedDataTask* SourceMeshData,
		const FStaticMeshLODResources* LODModel,
		TConstArrayView<FSignedDistanceFieldBuildSectionData> SectionData,
		bool bIncludeTranslucentTriangles,
		bool bInstantiable);

	const FEmbreeGeometry* AddGeometry(const FEmbreeGeometryAsset* GeometryAsset);

	void Commit();

	FString MeshName;
	bool bGenerateAsIfTwoSided = false;

	RTCDevice Device = nullptr;
	RTCScene Scene = nullptr;

	TIndirectArray<FEmbreeGeometryAsset> GeometryAssets;
	TIndirectArray<FEmbreeGeometry> Geometries;

	int32 NumTrianglesTotal = 0;
	bool bMostlyTwoSided = false;
};

struct FEmbreeRay : public RTCRayHit
{
	FEmbreeRay()
		: ElementIndex(-1)
	{
		hit.u = hit.v = 0;
		ray.time = 0;
		ray.mask = 0xFFFFFFFF;
		hit.geomID = RTC_INVALID_GEOMETRY_ID;
		hit.instID[0] = RTC_INVALID_GEOMETRY_ID;
		hit.primID = RTC_INVALID_GEOMETRY_ID;
	}

	FVector3f GetHitNormal() const
	{
		return FVector3f(-hit.Ng_x, -hit.Ng_y, -hit.Ng_z).GetSafeNormal();
	}

	bool IsHitTwoSided() const
	{
		return ElementIndex == 1;
	}

	int32 ElementIndex; // Material Index
};

#if USE_EMBREE_MAJOR_VERSION >= 4
struct FEmbreeRayQueryContext : public RTCRayQueryContext
{
	FEmbreeRayQueryContext()
		: ElementIndex(-1)
	{}
#else
struct FEmbreeIntersectionContext : public RTCIntersectContext
{
	FEmbreeIntersectionContext()
		: ElementIndex(-1)
	{}
#endif

	bool IsHitTwoSided() const
	{
		return ElementIndex == 1;
	}

	int32 SkipPrimId = RTC_INVALID_GEOMETRY_ID;
	int32 ElementIndex; // Material Index
};

void SetupEmbreeScene(FString MeshName, bool bGenerateAsIfTwoSided, FEmbreeScene& OutEmbreeScene);
void DeleteEmbreeScene(FEmbreeScene& EmbreeScene);
bool AddMeshDataToEmbreeScene(FEmbreeScene& EmbreeScene, const FMeshDataForDerivedDataTask& MeshData, bool bIncludeTranslucentTriangles);
void GenerateStratifiedUniformHemisphereSamples(int32 NumSamples, FRandomStream& RandomStream, TArray<FVector3f>& Samples);

} // namespace MattekarMeshRep
