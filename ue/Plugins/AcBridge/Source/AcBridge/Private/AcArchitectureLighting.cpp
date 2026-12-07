#include "AcArchitectureLighting.h"

#include "DistanceFieldAtlas.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "MeshCardBuild.h"
#include "StaticMeshResources.h"

#if WITH_EDITOR
#include "MeshDescription.h"
#include "StaticMeshAttributes.h"
#include "UObject/Package.h"
#endif

FString AcArchitectureLighting::Check(UStaticMesh& Mesh)
{
	const FStaticMeshRenderData* RenderData = Mesh.GetRenderData();
	if (!RenderData || RenderData->LODResources.IsEmpty())
	{
		return TEXT("has no render geometry");
	}
	if (Mesh.GetStaticMaterials().IsEmpty()) { return TEXT("has no material bindings"); }
	for (const FStaticMaterial& Slot : Mesh.GetStaticMaterials())
	{
		if (!Slot.MaterialInterface) { return TEXT("has a missing material binding"); }
		if (Slot.MaterialInterface->IsTwoSided())
		{
			return TEXT("uses a two-sided material: hollow architecture needs one-sided capture, not foliage box cards");
		}
	}
#if WITH_EDITOR
	if (const FString Problem = CheckWinding(Mesh); !Problem.IsEmpty()) { return Problem; }
	// These queues finish after static-mesh compilation. Do not reject valid cold-cache assets.
	if (GDistanceFieldAsyncQueue) { GDistanceFieldAsyncQueue->BlockUntilBuildComplete(&Mesh, false); }
	if (GCardRepresentationAsyncQueue) { GCardRepresentationAsyncQueue->BlockUntilBuildComplete(&Mesh, false); }
#endif
	const FStaticMeshLODResources& Lod = RenderData->LODResources[0];
	const FDistanceFieldVolumeData* Field = Lod.DistanceFieldData;
	if (!Field || !Field->LocalSpaceMeshBounds.IsValid || Field->Mips[0].NumDistanceFieldBricks <= 0 ||
		Field->AlwaysLoadedMip.IsEmpty())
	{
		return TEXT("has no usable distance field; rebuild its lighting representation before replacing native occlusion");
	}
	if (Field->bMostlyTwoSided)
	{
		return TEXT("has an unsigned two-sided distance field; rebuild the closed architecture as one-sided");
	}
	const FCardRepresentationData* Cards = Lod.CardRepresentationData;
	if (!Cards || Cards->MeshCardsBuildData.CardBuildData.IsEmpty())
	{
		return TEXT("has no Lumen cards; rebuild its lighting representation before replacing native occlusion");
	}
	if (Cards->MeshCardsBuildData.bMostlyTwoSided)
	{
		return TEXT("has foliage box cards; rebuild with one-sided architectural materials and distance fields");
	}
	return FString();
}

#if WITH_EDITOR
bool AcArchitectureLighting::ShouldValidateWinding(const UStaticMesh& Mesh)
{
	if (!Mesh.GetPackage()->GetName().StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/")) ||
		Mesh.GetStaticMaterials().IsEmpty()) { return false; }
	for (const FStaticMaterial& Slot : Mesh.GetStaticMaterials())
	{
		// Foliage deliberately draws both faces. It is not closed replacement architecture.
		if (!Slot.MaterialInterface || Slot.MaterialInterface->IsTwoSided()) { return false; }
	}
	return true;
}

FString AcArchitectureLighting::CheckWinding(const UStaticMesh& Mesh)
{
	for (int32 Level = 0; Level < Mesh.GetNumSourceModels(); ++Level)
	{
		const FMeshDescription* Description = Mesh.GetMeshDescription(Level);
		if (!Description)
		{
			// Reduced LODs need not have an authored description; LOD0 always must.
			if (Level == 0) { return TEXT("has no authored LOD0 geometry for winding validation"); }
			continue;
		}
		const FStaticMeshConstAttributes Attributes(*Description);
		const TVertexAttributesConstRef<FVector3f> Positions = Attributes.GetVertexPositions();
		const TVertexInstanceAttributesConstRef<FVector3f> Normals = Attributes.GetVertexInstanceNormals();
		double Agreement = 0;
		double DoubleArea = 0;
		for (const FTriangleID Triangle : Description->Triangles().GetElementIDs())
		{
			const TArrayView<const FVertexInstanceID> Instances = Description->GetTriangleVertexInstances(Triangle);
			const FVector3f First = Positions[Description->GetVertexInstanceVertex(Instances[0])];
			const FVector3f Second = Positions[Description->GetVertexInstanceVertex(Instances[1])];
			const FVector3f Third = Positions[Description->GetVertexInstanceVertex(Instances[2])];
			const FVector3f AreaNormal = FVector3f::CrossProduct(Third - First, Second - First);
			const FVector3f ShadingNormal = (Normals[Instances[0]] + Normals[Instances[1]] + Normals[Instances[2]]) / 3.f;
			if (AreaNormal.ContainsNaN() || ShadingNormal.ContainsNaN())
			{
				return FString::Printf(TEXT("LOD%d has non-finite positions or normals"), Level);
			}
			Agreement += FVector3f::DotProduct(AreaNormal, ShadingNormal);
			DoubleArea += AreaNormal.Size();
		}
		if (DoubleArea <= 0 || Agreement <= DoubleArea * .5)
		{
			return FString::Printf(TEXT("LOD%d winding disagrees with its shading normals or has no usable faces; "
				"correct the export/import handedness instead of hiding it with a two-sided material"), Level);
		}
	}
	if (Mesh.GetNumSourceModels() == 0) { return TEXT("has no authored geometry for winding validation"); }
	return FString();
}
#endif
