#pragma once

#include "CoreMinimal.h"
class UInstancedStaticMeshComponent;

namespace AcHoltburgTrees
{
    bool IsEligible(uint32 Landblock, uint32 Surface, uint8 Rendition);
    bool ReplaceCrown(UInstancedStaticMeshComponent& Component,
        uint32 Landblock, uint8 Rendition);
}
