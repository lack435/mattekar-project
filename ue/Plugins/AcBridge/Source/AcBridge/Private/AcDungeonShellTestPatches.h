#pragma once

#if WITH_DEV_AUTOMATION_TESTS
#include "AcEnvCellPatch.h"
#include "Engine/StaticMesh.h"
#include "StaticMeshResources.h"

class UMaterialInterface;
UStaticMesh* MakeEarthAlcoveTestFixture(UMaterialInterface* Material, bool bOpenBack = false, bool bInternalFace = false);

// Build install-style planar metadata from the native automation fixtures.
static TArray<FAcEnvCellPatch> MakeDungeonTestPatches(const UStaticMesh& Mesh)
{
	TArray<FAcEnvCellPatch> Result;
	const FStaticMeshLODResources& Level = Mesh.GetRenderData()->LODResources[0];
	const FPositionVertexBuffer& Positions = Level.VertexBuffers.PositionVertexBuffer;
	TArray<uint32> Indices;
	Level.IndexBuffer.GetCopy(Indices);
	for (const FStaticMeshSection& Section : Level.Sections)
	{
		for (uint32 Triangle = 0; Triangle < Section.NumTriangles; ++Triangle)
		{
			TArray<FVector> Points;
			for (uint32 Corner = 0; Corner < 3; ++Corner)
			{
				Points.Add(FVector(Positions.VertexPosition(Indices[Section.FirstIndex + Triangle * 3 + Corner])) * FVector(.01, -.01, .01));
			}
			FAcEnvCellPatch Patch;
			Patch.Slot = Section.MaterialIndex;
			Patch.Normal = FVector::CrossProduct(Points[1] - Points[0], Points[2] - Points[0]).GetSafeNormal();
			Patch.Distance = FVector::DotProduct(Patch.Normal, Points[0]);
			const FVector Along = AcEnvCellPatch::Along(Patch.Normal);
			const FVector Up = FVector::CrossProduct(Patch.Normal, Along);
			for (const FVector& Point : Points)
			{
				Patch.Outline.Emplace(FVector::DotProduct(Point, Along), FVector::DotProduct(Point, Up));
			}
			Result.Add(MoveTemp(Patch));
		}
	}
	return Result;
}
#endif
