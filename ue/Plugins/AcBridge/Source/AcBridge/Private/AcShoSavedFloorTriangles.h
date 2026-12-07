#pragma once

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Engine/StaticMesh.h"
#include "MeshDescription.h"
#include "StaticMeshAttributes.h"
#include "StaticMeshResources.h"

/** The saved Sho floor-normal tests' view of a level's triangles (AcShoGrocerFloorNormalsTests,
 * AcShoTowerFloorNormalsTests). */
namespace AcShoSavedFloor
{
	/** A triangle's corners and their shading normals. */
	struct FFloorTriangle
	{
		FVector3f Corners[3] = {FVector3f::ZeroVector, FVector3f::ZeroVector, FVector3f::ZeroVector};
		FVector3f Normals[3] = {FVector3f::ZeroVector, FVector3f::ZeroVector, FVector3f::ZeroVector};
	};

	/** One level's triangles: its imported mesh description, or the built render data of a level reduced
	 * from LOD0, which has none (a Sho room's far level, #5005). Empty when neither is available. */
	inline TArray<FFloorTriangle> LevelTriangles(UStaticMesh& Mesh, int32 Level)
	{
		TArray<FFloorTriangle> Triangles;
		if (FMeshDescription* Description = Mesh.GetMeshDescription(Level))
		{
			FStaticMeshAttributes Attributes(*Description);
			const TVertexAttributesRef<FVector3f> Positions = Attributes.GetVertexPositions();
			const TVertexInstanceAttributesRef<FVector3f> Normals = Attributes.GetVertexInstanceNormals();
			for (const FTriangleID Triangle : Description->Triangles().GetElementIDs())
			{
				const TArrayView<const FVertexInstanceID> Instances = Description->GetTriangleVertexInstances(Triangle);
				FFloorTriangle& Out = Triangles.AddDefaulted_GetRef();
				for (int32 Corner = 0; Corner < 3; ++Corner)
				{
					Out.Corners[Corner] = Positions[Description->GetVertexInstanceVertex(Instances[Corner])];
					Out.Normals[Corner] = Normals[Instances[Corner]];
				}
			}
			return Triangles;
		}
		const FStaticMeshRenderData* Render = Mesh.GetRenderData();
		if (!Mesh.IsReductionActive(Level) || !Render || !Render->LODResources.IsValidIndex(Level))
		{
			return Triangles;
		}
		const FStaticMeshLODResources& Resources = Render->LODResources[Level];
		TArray<uint32> Indices;
		Resources.IndexBuffer.GetCopy(Indices);
		for (int32 Index = 0; Index + 2 < Indices.Num(); Index += 3)
		{
			FFloorTriangle& Out = Triangles.AddDefaulted_GetRef();
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				const uint32 Vertex = Indices[Index + Corner];
				Out.Corners[Corner] = Resources.VertexBuffers.PositionVertexBuffer.VertexPosition(Vertex);
				Out.Normals[Corner] = FVector3f(Resources.VertexBuffers.StaticMeshVertexBuffer.VertexTangentZ(Vertex));
			}
		}
		return Triangles;
	}
}
#endif
