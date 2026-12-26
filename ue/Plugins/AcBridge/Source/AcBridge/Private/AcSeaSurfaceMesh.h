#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"

class UMaterialInstanceDynamic;
class UAcUploadedMeshComponent;
struct FAcPackedMeshSection;
struct FProcMeshSection;

namespace AcSeaSurfaceMesh
{
	inline constexpr int32 SwellSubdivisions = 8;
	// Covers the material's vertical displacement (swell, open-sea swells, breakers and the shore lift).
	inline constexpr double WaveBoundsPadCm = 400.0;

	// The water section's box is the flat base sheet, below the displaced surface the previous frame
	// wrote to depth. An occlusion query on that box then fails against the sheet's own crests, so the
	// tile drops out every other frame or so (#8140). Pad it to cover the displacement.
	void PadWaveBounds(FProcMeshSection& Water);

	void BuildSpraySection(const FProcMeshSection& Water, TConstArrayView<uint8> SurfProximity,
		FProcMeshSection& OutSection);
	void AddSpray(UAcUploadedMeshComponent& Mesh, UMaterialInstanceDynamic& Surface, FAcPackedMeshSection&& Spray);

	// Positions and UVs are local to one ownership rectangle. UVs run south to north.
	void Subdivide(TArray<FVector>& InOutPositions, TArray<FVector>& InOutNormals,
		TArray<FVector2D>& InOutUVs, TArray<int32>& InOutTriangles, TConstArrayView<uint8> SurfProximity);
}
