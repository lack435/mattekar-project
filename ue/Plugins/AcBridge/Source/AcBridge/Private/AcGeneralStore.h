#pragma once

#include "CoreMinimal.h"

class AActor;
class UStaticMeshComponent;
struct FAcScenePlacement;

// Shared general-store architecture; IDs describe the prefab, never a town location.
namespace AcGeneralStore
{
    constexpr uint32 ExteriorId = 0x01000A2B;
    inline bool IsRoom(uint32 Shape) { return Shape >= 0x033D0000 && Shape <= 0x033D0011; }
    inline bool IsStair(uint32 ModelId) { return ModelId == 0x020001B4 || ModelId == 0x02000278; }
    inline const FName BasementLightTag(TEXT("GeneralStoreBasementLight"));

    bool AttachExterior(UStaticMeshComponent& Source, uint32 ModelId);
    void AttachRoom(UStaticMeshComponent& Source, uint32 Shape,
        const TMap<FName, int32>& Slots, const TArray<uint32>& Surfaces);
    void AttachStructure(UStaticMeshComponent& Source, uint32 Shape, uint32 ModelId);
    void AttachStairs(UStaticMeshComponent& Source, uint32 ModelId);
    bool IsLightAboveBasement(const FAcScenePlacement& Light, const FAcScenePlacement& Building);
    float LightSourceRadius(const AActor* Owner, float Radius);
}
