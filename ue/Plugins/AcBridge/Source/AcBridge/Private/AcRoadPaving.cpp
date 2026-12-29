#include "AcRoadPaving.h"
#include "AcRoadPavingPlacement.h"
#include "AcInstancedLod.h"
#include "AcBridgeLog.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "StaticMeshResources.h"
#include "Util/AcMeshCollision.h"
#include "Util/AcMeshGeometry.h"

namespace
{
    const TCHAR* const PavingMaterialPath = TEXT("/Game/Mattekar/RuntimeContent/M_AcHoltburgRoadStone.M_AcHoltburgRoadStone");

    FString PrototypeMeshPath(int32 Index)
    {
        const FString Name = FString::Printf(TEXT("SM_HoltburgRoadStone%02d"), Index);
        return TEXT("/Game/Mattekar/RuntimeContent/HoltburgRoads/") + Name + TEXT(".") + Name;
    }
}

void AcRoadPaving::PrototypePaths(TArray<FSoftObjectPath>& OutPaths)
{
    OutPaths.Reset(PrototypeCount + 1);
    OutPaths.Add(FSoftObjectPath(PavingMaterialPath));
    for (int32 Index = 0; Index < PrototypeCount; ++Index)
    {
        OutPaths.Add(FSoftObjectPath(PrototypeMeshPath(Index)));
    }
}

// The plane through the vertices of the prototype's upper face, inside its worn rim. Level at Highest for a
// mesh that keeps no vertices for the CPU.
static AcRoadPaving::FStoneTop FindTop(const UStaticMesh& Mesh, double Highest)
{
    AcRoadPaving::FStoneTop Top;
    Top.HeightCm = Highest;
    const FStaticMeshRenderData* Data = Mesh.GetRenderData();
    if (!Mesh.bAllowCPUAccess || !Data || Data->LODResources.IsEmpty()) { return Top; }
    const FStaticMeshVertexBuffers& Buffers = Data->LODResources[0].VertexBuffers;
    if (!Buffers.PositionVertexBuffer.GetVertexData() || !Buffers.StaticMeshVertexBuffer.GetTangentData()) { return Top; }
    constexpr float LeastUp = 0.95f;
    TArray<FVector, TInlineAllocator<32>> Points;
    FVector Middle(FVector::ZeroVector);
    for (uint32 Index = 0; Index < Buffers.PositionVertexBuffer.GetNumVertices(); ++Index)
    {
        if (Buffers.StaticMeshVertexBuffer.VertexTangentZ(Index).Z > LeastUp)
        {
            Middle += Points.Add_GetRef(FVector(Buffers.PositionVertexBuffer.VertexPosition(Index)));
        }
    }
    if (Points.IsEmpty()) { return Top; }
    Middle /= Points.Num();
    // Least squares about the middle.
    double XX = 0.0, XY = 0.0, YY = 0.0, XZ = 0.0, YZ = 0.0;
    for (const FVector& Point : Points)
    {
        const FVector Offset = Point - Middle;
        XX += Offset.X * Offset.X;
        XY += Offset.X * Offset.Y;
        YY += Offset.Y * Offset.Y;
        XZ += Offset.X * Offset.Z;
        YZ += Offset.Y * Offset.Z;
    }
    const double Determinant = XX * YY - XY * XY;
    if (Determinant <= UE_KINDA_SMALL_NUMBER) { return Top; }
    Top.SlopeX = (XZ * YY - YZ * XY) / Determinant;
    Top.SlopeY = (YZ * XX - XZ * XY) / Determinant;
    Top.HeightCm = Middle.Z - Top.SlopeX * Middle.X - Top.SlopeY * Middle.Y;
    return Top;
}

bool AcRoadPaving::LoadPrototypes(TArray<TObjectPtr<UStaticMesh>>& OutMeshes, TArray<FVector>& OutSizes,
    TArray<FStoneTop>& OutTops, TObjectPtr<UMaterialInterface>& OutMaterial)
{
    OutMeshes.Reset();
    OutSizes.Reset();
    OutTops.Reset();
    OutMaterial = LoadObject<UMaterialInterface>(nullptr, PavingMaterialPath);
    if (!OutMaterial)
    {
        UE_LOG(LogAcWorldStream, Warning, TEXT("road paving material missing; terrain keeps its textured road"));
        return false;
    }
    for (int32 Index = 0; Index < PrototypeCount; ++Index)
    {
        const FString Path = PrototypeMeshPath(Index);
        UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, *Path);
        if (!Mesh || AcUtil::Lod0GeometryBox(*Mesh).GetSize().GetMin() <= 0)
        {
            UE_LOG(LogAcWorldStream, Warning, TEXT("road paving mesh missing/invalid: %s; terrain keeps its textured road"), *Path);
            OutMeshes.Reset();
            OutSizes.Reset();
            OutTops.Reset();
            OutMaterial = nullptr;
            return false;
        }
        OutMeshes.Add(Mesh);
        const FBox Geometry = AcUtil::Lod0GeometryBox(*Mesh);
        OutSizes.Add(Geometry.GetSize());
        OutTops.Add(FindTop(*Mesh, Geometry.Max.Z));
    }
    return true;
}

UInstancedStaticMeshComponent* AcRoadPaving::Realize(AActor* Owner, UMaterialInstanceDynamic* Terrain,
    UStaticMesh* Mesh, UMaterialInterface* Material, const FLayout& Layout, int32 Prototype,
    int32 CullStartCm, int32 CullEndCm)
{
    if (!Owner || !Terrain || !Mesh || !Material || !Layout.Instances.IsValidIndex(Prototype) ||
        Layout.Instances[Prototype].IsEmpty())
    {
        return nullptr;
    }
    const TArray<FTransform>& Instances = Layout.Instances[Prototype];
    const TArray<float>& Shoulders = Layout.Shoulders[Prototype];
    static const TArray<float> NoPools;
    const TArray<float>& Pools = Layout.Pools.IsValidIndex(Prototype) ? Layout.Pools[Prototype] : NoPools;
    UInstancedStaticMeshComponent* Component = AcInstancedLod::NewComponent(*Owner);
    Component->ComponentTags.Add(ComponentTag);
    Component->SetMobility(EComponentMobility::Static);
    Component->SetupAttachment(Owner->GetRootComponent());
    Component->SetStaticMesh(Mesh);
    Component->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    // Opted out of the camera (#2804): the stones lie flush on terrain that already stops it, and a
    // complex body per instance would build thousands of bodies on the game thread per landblock.
    AcUtil::OptOutOfCameraCollision(*Component);
    Component->SetCanEverAffectNavigation(false);
    // The flush stones leave the terrain under them as their GI proxy: in the distance field they
    // stop Lumen's traces short of it (#4109). Shadows are unchanged.
    Component->SetAffectDistanceFieldLighting(false);
    Component->SetAffectDynamicIndirectLighting(false);
    // Remastered World Art only; RefreshTerrainSplatArray toggles resident groups on a switch.
    Component->SetVisibility(Terrain->K2_GetScalarParameterValue(TEXT("HoltburgGroundStrength")) > .5f);
    Component->SetCullDistances(CullStartCm, CullEndCm);
    UMaterialInstanceDynamic* StoneMaterial = UMaterialInstanceDynamic::Create(Material, Component);
    StoneMaterial->CopyMaterialUniformParameters(Terrain);
    Component->SetMaterial(0, StoneMaterial);
    // 0: shoulder burial; 1: standing-water eligibility (paving_pools.py).
    Component->NumCustomDataFloats = 2;
    Component->PreAllocateInstancesMemory(Instances.Num());
    Component->AddInstances(Instances, false, false, false);
    for (int32 Index = 0; Index < Instances.Num(); ++Index)
    {
        Component->SetCustomDataValue(Index, 0, Shoulders.IsValidIndex(Index) ? Shoulders[Index] : 0.0f, false);
        Component->SetCustomDataValue(Index, 1, Pools.IsValidIndex(Index) ? Pools[Index] : 0.0f, false);
    }
    Owner->AddInstanceComponent(Component);
    AcInstancedLod::MatchComponentSwaps(*Component);
    Component->RegisterComponent();
    return Component;
}
