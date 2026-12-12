#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "UObject/NameTypes.h"

class UStaticMeshComponent;
struct FAcScenePlacement;

namespace AcHoltburgInteriors
{
	/** A room shape Holtburg's buildings are built from: every copy takes Holtburg's interior. */
	bool IsSharedRoom(uint32 ShapeKey);
	/** A structure setup (a brace, joinery, a column, the forge) dressed wherever it is placed. */
	bool IsStructure(uint32 SetupId);
	/** On a brace's mesh: the mage building's front-door knee brace, shaved where it crosses the fitted jamb. */
	inline const FName MageDoorBraceTag(TEXT("MattekarMageDoorBrace"));
	/** Whether Brace is the knee brace by the mage building's front door, at that building in Placements (#7845). */
	bool IsMageDoorBrace(const FAcScenePlacement& Brace, const TArray<FAcScenePlacement>& Placements);
	int32 SurfaceKind(uint32 Surface);
	void AttachCell(UStaticMeshComponent& Mesh, uint32 ShapeKey, const TMap<FName, int32>& Slots, const TArray<uint32>& Surfaces);
	void AttachStructure(UStaticMeshComponent& Mesh, uint32 SetupId);
	void AttachExterior(UStaticMeshComponent& Mesh, uint32 ModelId);
}
