
#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "MeshUVChannelInfo.h"
#include "StaticMeshResources.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"

class UMaterialInterface;
class UObject;
class UProceduralMeshComponent;
class UStaticMesh;
class UStaticMeshComponent;
struct FMeshDescription;
struct FProcMeshSection;

namespace AcHoltburgDetailMesh
{
    // The component tag Attach gives a building's detail copy, which has only generated names otherwise.
    inline const FName DetailTag{TEXT("HoltburgBuildingDetail")};

    struct FCollision;

    // Frees render data no mesh took over, on the render thread when UploadBuffers has created its buffers.
    struct FFreeRenderData
    {
        void operator()(FStaticMeshRenderData* RenderData) const;
    };

    // Worker output for Create: the render data and each slot's texture-streaming density, measured
    // with the geometry because neither the game thread nor a cooked build can afford to later (#3671).
    struct FRenderData
    {
        TUniquePtr<FStaticMeshRenderData, FFreeRenderData> Mesh;
        TArray<FMeshUVChannelInfo> UVChannels;
        // The triangle body CookCollision made, for a mesh whose triangles answer queries; else the mesh cooks its
        // own on the game thread when a component first asks for it.
        TSharedPtr<FCollision, ESPMode::ThreadSafe> Collision;

        bool IsValid() const { return Mesh.IsValid(); }
        // The memory this holds. The triangle body's part is an estimate on the high side.
        uint64 GetBytes() const;
    };

    // What a cooked build keeps in RAM once a mesh is on the graphics card (the editor keeps everything).
    enum class ECpuCopy : uint8
    {
        Whole,
        // The triangles of the nearest and coarsest levels: wall mounts measure the stone's relief on the first
        // (FAcWallReliefDepth), and a body cooks from the last. Generated dungeon rooms, tens of MB each (#9608).
        Shape
    };

    // Any thread: one polygon group per section, named detail_<index>, basis and colors preserved.
    // False on empty or malformed input.
    bool BuildDescription(TConstArrayView<FProcMeshSection> Sections, FMeshDescription& OutDescription);
    // Any thread: the fast-build LOD0 render data of a built description, section N drawing
    // material slot N. Invalid on an empty description or one whose group count is not MaterialCount.
    FRenderData BuildRenderData(const FMeshDescription& Description, int32 MaterialCount);
    // Any thread: preserve a donor's reduced LODs after fitting each to the same region.
    FRenderData BuildRenderData(TConstArrayView<const FMeshDescription*> Descriptions, int32 MaterialCount,
        ECpuCopy CpuCopy = ECpuCopy::Whole);
    // Any thread: levels with their own slots (a Remastered item, #4526): level I's group N draws slot FirstSlots[I] + N,
    // of SlotCount. Invalid when a level's groups run past SlotCount.
    FRenderData BuildRenderData(TConstArrayView<const FMeshDescription*> Descriptions, TConstArrayView<int32> FirstSlots,
        int32 SlotCount, ECpuCopy CpuCopy = ECpuCopy::Whole, bool bFullPrecisionUVs = false);
    // Any thread: cook the level's triangles as the body the engine would cook from it (LODForCollision) on the game
    // thread, which took 22-72 ms for one tunnel piece (#9613). The caller sets the created mesh's LODForCollision.
    void CookCollision(FRenderData& Data, int32 Level);
    // Any thread but the render thread, as the last step before Create: create and fill the graphics buffers here, so
    // that the render thread has none of it left when the mesh appears. One dungeon room took it up to 30 ms.
    void UploadBuffers(FRenderData& Data);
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
