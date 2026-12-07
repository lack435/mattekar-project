#pragma once

#include "CoreTypes.h"
#include "Containers/Array.h"

class UStaticMeshComponent;

namespace AcAncientSanctuary
{
inline constexpr uint32 ExteriorId = 0x01000F69;
bool IsSupported(uint32 ModelOrShape);
TArray<const TCHAR*> MeshNames(uint32 Model);
/** Attach the authored parts for Model; OutParts, when given, receives the parts added now. */
bool AttachExterior(UStaticMeshComponent& Source, uint32 Model, TArray<UStaticMeshComponent*>* OutParts = nullptr);
void AttachRoom(UStaticMeshComponent& Source, uint32 Shape);
}
