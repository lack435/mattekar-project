#include "AcAuthoredMeshCollision.h"

#include "Engine/StaticMesh.h"
#include "PhysicsEngine/BodySetup.h"
#include "StaticMeshResources.h"

static constexpr int32 MinCollisionLodTriangles = 10000;
static constexpr double MinCollisionTriangleShare = 0.05;

bool AcAuthoredMeshCollision::IsInScope(FStringView PackagePath)
{
	// Biome meshes included: Holtburg's contact stones take their camera body from a biome rock.
	return PackagePath.StartsWith(TEXT("/Game/Mattekar/Rendition/"));
}

FString AcAuthoredMeshCollision::Check(const UStaticMesh& Mesh)
{
	// Analytic camera cores survive cooking without render-triangle collision.
	const UBodySetup* BodySetup = Mesh.GetBodySetup();
	if (!BodySetup)
	{
		return FString::Printf(TEXT("%s has no body setup, so it cooks no collision and the camera passes "
			"through it in a packaged build."), *Mesh.GetPathName());
	}
	if (BodySetup->bNeverNeedsCookedCollisionData)
	{
		return FString::Printf(TEXT("%s is marked never to need cooked collision, so a packaged build has "
			"no triangles for the camera to trace."), *Mesh.GetPathName());
	}
	if (BodySetup->GetCollisionTraceFlag() == CTF_UseSimpleAsComplex)
	{
		if (BodySetup->AggGeom.GetElementCount() > 0)
		{
			return FString();
		}
		return FString::Printf(TEXT("%s uses simple collision as complex without a simple camera body; "
			"add an authored core or use complex-as-simple."), *Mesh.GetPathName());
	}
	if (!Mesh.ContainsPhysicsTriMeshData(BodySetup->bMeshCollideAll))
	{
		return FString::Printf(TEXT("%s has no triangles with collision enabled in its collision LOD (%d), so "
			"the cook has nothing for the camera to trace."), *Mesh.GetPathName(), Mesh.LODForCollision);
	}
	if (const int32 Wanted = WantedCollisionLod(Mesh); Mesh.LODForCollision < Wanted)
	{
		return FString::Printf(TEXT("%s cooks its camera body from LOD %d (%d triangles); LOD %d (%d triangles) "
			"answers the camera as well at a fraction of the package size. Set its LOD for collision to %d "
			"(ue/Tools/collision_lod.py, #3510)."), *Mesh.GetPathName(), Mesh.LODForCollision,
			Mesh.GetNumTriangles(Mesh.LODForCollision), Wanted, Mesh.GetNumTriangles(Wanted), Wanted);
	}
	return FString();
}

int32 AcAuthoredMeshCollision::WantedCollisionLod(TConstArrayView<int32> TrianglesPerLod, int32 Current)
{
	if (TrianglesPerLod.IsEmpty() || TrianglesPerLod[0] < MinCollisionLodTriangles)
	{
		return Current;
	}
	int32 Deepest = 0;
	for (int32 Lod = 1; Lod < TrianglesPerLod.Num(); ++Lod)
	{
		if (TrianglesPerLod[Lod] >= MinCollisionTriangleShare * TrianglesPerLod[0])
		{
			Deepest = Lod;
		}
	}
	return FMath::Max(Current, Deepest);
}

static int32 CollisionTriangles(const UStaticMesh& Mesh, int32 Lod)
{
	const FStaticMeshRenderData* RenderData = Mesh.GetRenderData();
	if (!RenderData || !RenderData->LODResources.IsValidIndex(Lod))
	{
		return 0;
	}
	int32 Triangles = 0;
	const FStaticMeshSectionArray& Sections = RenderData->LODResources[Lod].Sections;
	for (int32 Section = 0; Section < Sections.Num(); ++Section)
	{
		if (Mesh.GetSectionInfoMap().Get(Lod, Section).bEnableCollision)
		{
			Triangles += Sections[Section].NumTriangles;
		}
	}
	return Triangles;
}

TArray<int32> AcAuthoredMeshCollision::CollisionTrianglesPerLod(const UStaticMesh& Mesh)
{
	TArray<int32> Triangles;
	for (int32 Lod = 0; Lod < Mesh.GetNumLODs(); ++Lod)
	{
		Triangles.Add(CollisionTriangles(Mesh, Lod));
	}
	return Triangles;
}

int32 AcAuthoredMeshCollision::WantedCollisionLod(const UStaticMesh& Mesh)
{
	return WantedCollisionLod(CollisionTrianglesPerLod(Mesh), Mesh.LODForCollision);
}

bool AcAuthoredMeshCollision::IsInNavigationScope(FStringView PackagePath)
{
	return PackagePath.StartsWith(TEXT("/Game/Mattekar/"));
}

bool AcAuthoredMeshCollision::ClearNavigationData(UStaticMesh& Mesh)
{
	if (!Mesh.bHasNavigationData && !Mesh.GetNavCollision())
	{
		return false;
	}
	Mesh.MarkAsNotHavingNavigationData();
	return true;
}

bool AcAuthoredMeshCollision::ApplyWantedCollisionLod(UStaticMesh& Mesh)
{
	const int32 Wanted = WantedCollisionLod(Mesh);
	if (Wanted == Mesh.LODForCollision)
	{
		return false;
	}
	Mesh.LODForCollision = Wanted;
	// The editor's body was cooked from the old LOD; rebuild it as the engine does for its other collision settings.
	if (UBodySetup* BodySetup = Mesh.GetBodySetup())
	{
		BodySetup->InvalidatePhysicsData();
		BodySetup->CreatePhysicsMeshes();
	}
	return true;
}
