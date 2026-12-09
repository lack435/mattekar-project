#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "UObject/NameTypes.h"

class UStaticMeshComponent;

namespace AcHoltburgInteriors
{
	bool IsSharedRoom(uint32 ShapeKey);
	bool IsRetailRoom(uint32 FullCellId, uint32 ShapeKey);
	int32 SurfaceKind(uint32 Surface);
	void AttachCell(UStaticMeshComponent& Mesh, uint32 ShapeKey, const TMap<FName, int32>& Slots, const TArray<uint32>& Surfaces);
	void AttachStructure(UStaticMeshComponent& Mesh, uint32 SetupId);
	void AttachExterior(UStaticMeshComponent& Mesh, uint32 ModelId);
}
