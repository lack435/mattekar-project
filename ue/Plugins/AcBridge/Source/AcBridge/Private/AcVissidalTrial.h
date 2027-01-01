#pragma once

#if WITH_EDITOR
#include "CoreTypes.h"

class UStaticMesh;
class UStaticMeshComponent;

namespace AcVissidalTrial
{
	bool IsEnabled();
	UStaticMesh* FindReplacement(uint32 ModelId, const UStaticMesh& Resolved);
	void BindPigment(UStaticMeshComponent& Component, uint32 ModelId);
	void AttachShelter(UStaticMeshComponent& Source, uint32 ModelOrShape);
}
#endif
