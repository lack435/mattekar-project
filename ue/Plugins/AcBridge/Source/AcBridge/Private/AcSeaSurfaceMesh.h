#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"

class UMaterialInstanceDynamic;
class UProceduralMeshComponent;
struct FProcMeshSection;

namespace AcSeaSurfaceMesh
{
	inline constexpr int32 SwellSubdivisions = 8;

	void BuildSpraySection(const FProcMeshSection& Water, TConstArrayView<uint8> SurfProximity,
		FProcMeshSection& OutSection);
	void AddSpray(UProceduralMeshComponent& Mesh, UMaterialInstanceDynamic& Surface,
		TConstArrayView<uint8> SurfProximity);

	// Positions and UVs are local to one ownership rectangle. UVs run south to north.
	void Subdivide(TArray<FVector>& InOutPositions, TArray<FVector>& InOutNormals,
		TArray<FVector2D>& InOutUVs, TArray<int32>& InOutTriangles, TConstArrayView<uint8> SurfProximity);
}
