#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Math/Transform.h"

namespace AcCore { struct FDatCellStruct; struct FDatGfxObjDrawing; struct FDatGfxObjSurfaceData; }
struct FAcEnvCell;
struct FAcRuntimeStaticMeshData;

namespace AcDatRoom
{
	void FillGeometry(const AcCore::FDatCellStruct& Shape, FAcEnvCell& OutCell,
		FAcRuntimeStaticMeshData* OutMesh = nullptr);
}

namespace AcDatMeshGeometry
{
	using FSections = TMap<uint32, TArray<uint32>>;
	void AppendGfxObj(const AcCore::FDatGfxObjDrawing& GfxObj, const AcCore::FDatGfxObjSurfaceData& Surfaces,
		const FTransform& Transform, FAcRuntimeStaticMeshData& OutMesh, FSections& OutSections);
	void FinishSections(FSections& Sections, FAcRuntimeStaticMeshData& OutMesh);
}
