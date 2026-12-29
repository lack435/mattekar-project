#pragma once
#include "CoreMinimal.h"
#include "UObject/ObjectPtr.h"
#include "UObject/SoftObjectPath.h"

class AActor;
class UStaticMesh;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class UInstancedStaticMeshComponent;

// World-wide physical road paving: the authored Holtburg stone prototypes instanced along every
// retail road. Placement is AcRoadPavingPlacement.h; the streamer owns the near-player window
// and time-slices the component builds (AcWorldStreamerRoadPaving.cpp).
namespace AcRoadPaving
{
struct FLayout;

// The walked face of a stone prototype, in the mesh's own frame: its height over the origin, and what
// it gains for each centimetre along X and Y. The stones are worn, so few are level.
struct FStoneTop
{
    double HeightCm = 0.0;
    double SlopeX = 0.0;
    double SlopeY = 0.0;
};

constexpr int32 PrototypeCount = 64;
inline const TCHAR* const ComponentTag = TEXT("AcRoadPaving");

// Soft paths of the paving material and the 64 authored stone prototypes, for async loading.
void PrototypePaths(TArray<FSoftObjectPath>& OutPaths);

// Resolve the loaded prototypes and material. Call once the paths above are resident (an
// asynchronous load has completed); on any missing or invalid asset the outputs are left empty
// and the terrain keeps its textured road. OutTops is each prototype's walked face.
bool LoadPrototypes(TArray<TObjectPtr<UStaticMesh>>& OutMeshes, TArray<FVector>& OutSizes,
    TArray<FStoneTop>& OutTops, TObjectPtr<UMaterialInterface>& OutMaterial);

// Create one prototype's instanced component for a layout on its terrain actor. Returns null when
// that prototype placed no stones. Stones add no gameplay collision.
UInstancedStaticMeshComponent* Realize(AActor* Owner, UMaterialInstanceDynamic* Terrain,
    UStaticMesh* Mesh, UMaterialInterface* Material, const FLayout& Layout, int32 Prototype,
    int32 CullStartCm, int32 CullEndCm);
}
