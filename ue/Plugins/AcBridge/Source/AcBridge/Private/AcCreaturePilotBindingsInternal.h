#pragma once

#include "Containers/Array.h"
#include "Math/TransformNonVectorized.h"

class UInstancedStaticMeshComponent;
class UMaterialInterface;
class UObject;
class UProceduralMeshComponent;
class UStaticMesh;

namespace AcCreatureBindingsInternal
{
	inline constexpr double UnitMeshExtentCm = 100.0;

	UStaticMesh* GetOrCreateLiquidGlobMesh(UMaterialInterface* FallbackMaterial);
	UInstancedStaticMeshComponent* CreateBindingIsm(UObject* Outer, UStaticMesh* StaticMesh,
		UMaterialInterface* Material, int32 CustomDataFloats);
	void UploadBindingInstances(UInstancedStaticMeshComponent* Mesh, const TArray<FTransform>& Transforms,
		const TArray<float>& CustomData, int32 CustomDataFloats);
	UProceduralMeshComponent* CreateBridgeMesh(UObject* Outer, UMaterialInterface* Material);
}
