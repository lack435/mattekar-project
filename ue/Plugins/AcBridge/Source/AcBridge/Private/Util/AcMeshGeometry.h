#pragma once

#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "StaticMeshResources.h"

// Stateless mesh-measurement helper: free functions only.
namespace AcUtil
{
	// The box of a mesh's drawn LOD0 geometry, in mesh space: what placement and fitting measure.
	// UStaticMesh::GetBoundingBox() is the culling box. A full mesh build (an editor rebuild, and
	// every cook) makes it the union of all LODs, and a reduced LOD can overshoot LOD0 by
	// centimetres (#4465). LOD0's own bounds ship in cooked data. A fast-built runtime mesh leaves
	// them empty; its culling box is LOD0 anyway.
	inline FBox Lod0GeometryBox(const UStaticMesh& Mesh)
	{
		if (const FStaticMeshRenderData* Data = Mesh.GetRenderData(); Data && !Data->LODResources.IsEmpty())
		{
			const FBoxSphereBounds& Lod0 = Data->LODResources[0].SourceMeshBounds;
			if (Lod0.SphereRadius > 0.0)
			{
				return Lod0.GetBox();
			}
		}
		return Mesh.GetBoundingBox();
	}

	// Where a component's drawn LOD0 geometry lies in the world. Its Bounds are the culling box, all LODs
	// and any bounds scale included.
	inline FBox DrawnGeometryBox(const UStaticMeshComponent& Part)
	{
		const UStaticMesh* Mesh = Part.GetStaticMesh();
		return Mesh ? Lod0GeometryBox(*Mesh).TransformBy(Part.GetComponentTransform()) : Part.Bounds.GetBox();
	}
}
