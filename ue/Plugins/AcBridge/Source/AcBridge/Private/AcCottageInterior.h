#pragma once

#include "CoreMinimal.h"

class UStaticMeshComponent;

namespace AcCottageInterior
{
inline constexpr uint32 ExteriorId = 0x01000BC3;
inline bool IsRoom(uint32 Shape) { return Shape >= 0x03480000 && Shape <= 0x03480004; }
inline bool IsTimber(uint32 Model) { return Model == 0x01000BC6 || Model == 0x01000BC7; }
void AttachRoom(UStaticMeshComponent& Source, uint32 Shape,
    const TMap<FName, int32>& Slots, const TArray<uint32>& Surfaces);
void AttachStructure(UStaticMeshComponent& Source, uint32 Model);
bool AttachExterior(UStaticMeshComponent& Source, uint32 Model);
}
