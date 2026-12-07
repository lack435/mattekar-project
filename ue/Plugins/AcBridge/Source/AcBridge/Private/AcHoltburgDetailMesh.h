
#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "MeshUVChannelInfo.h"
#include "StaticMeshResources.h"
#include "Templates/UniquePtr.h"

class UMaterialInterface;
class UObject;
class UProceduralMeshComponent;
class UStaticMesh;
class UStaticMeshComponent;
struct FMeshDescription;
struct FProcMeshSection;

namespace AcHoltburgDetailMesh
{
    // Worker output for Create: the render data and each slot's texture-streaming density, measured
    // with the geometry because neither the game thread nor a cooked build can afford to later (#3671).
    struct FRenderData
    {
        TUniquePtr<FStaticMeshRenderData> Mesh;
        TArray<FMeshUVChannelInfo> UVChannels;

        bool IsValid() const { return Mesh.IsValid(); }
    };

    // Any thread: one polygon group per section, named detail_<index>, basis and colors preserved.
    // False on empty or malformed input.
    bool BuildDescription(TConstArrayView<FProcMeshSection> Sections, FMeshDescription& OutDescription);
    // Any thread: the fast-build LOD0 render data of a built description, section N drawing
    // material slot N. Invalid on an empty description or one whose group count is not MaterialCount.
    FRenderData BuildRenderData(const FMeshDescription& Description, int32 MaterialCount);
    // Any thread: preserve a donor's reduced LODs after fitting each to the same region.
    FRenderData BuildRenderData(TConstArrayView<const FMeshDescription*> Descriptions, int32 MaterialCount);
    // Any thread: levels with their own slots (a Remastered item, #4526): level I's group N draws slot FirstSlots[I] + N,
    // of SlotCount. Invalid when a level's groups run past SlotCount.
    FRenderData BuildRenderData(TConstArrayView<const FMeshDescription*> Descriptions, TConstArrayView<int32> FirstSlots,
        int32 SlotCount);
    // Game thread: a transient static mesh over prepared render data; one material per section slot.
    // bRayTracing false builds no ray-tracing geometry (dressing whose drawn native shell traces for it).
    // SlotNames names the slots (detail_<index> for each it does not).
    UStaticMesh* Create(UObject* Outer, FRenderData RenderData, TConstArrayView<UMaterialInterface*> Materials,
        bool bRayTracing = true, TConstArrayView<FName> SlotNames = {});
    // Unregistered construction data becomes the single visible, cacheable detail mesh.
    UStaticMesh* Build(UProceduralMeshComponent& Sections);
    // Game thread: the unregistered visual component for a detail mesh, attached under its shell.
    // The caller assigns materials, then adds and registers it.
    UStaticMeshComponent* Attach(UStaticMeshComponent& Source, UStaticMesh& Mesh);
}
