#include "AcHoltburgTrees.h"
#include "AcTownDecorationAssets.h"
#include "AcBridgeLog.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "Util/AcMeshCollision.h"

bool AcHoltburgTrees::IsEligible(uint32 Landblock, uint32 Surface, uint8 Rendition)
{
    const uint32 X = Landblock >> 8, Y = Landblock & 255;
    return Rendition == 2 && X >= 0xA8 && X <= 0xAA && Y >= 0xB2 && Y <= 0xB5 &&
        (Surface == 0x080011B1 || Surface == 0x080011C7);
}

bool AcHoltburgTrees::ReplaceCrown(UInstancedStaticMeshComponent& Component,
    uint32 Landblock, uint8 Rendition)
{
    UStaticMesh* Original = Component.GetStaticMesh();
    if (!Original || Component.ComponentHasTag(TEXT("HoltburgTreeCrown"))) { return false; }
    uint32 Surface = 0;
    for (const FStaticMaterial& Slot : Original->GetStaticMaterials())
    {
        const uint32 Candidate = FCString::Strtoui64(*Slot.MaterialSlotName.ToString().Right(8), nullptr, 16);
        if (IsEligible(Landblock, Candidate, Rendition)) { Surface = Candidate; break; }
    }
    if (!Surface) { return false; }
    UStaticMesh* Crown = AcTownDecorationAssets::Resolve<UStaticMesh>(Surface == 0x080011B1
        ? TEXT("/Game/Mattekar/Rendition/WorldArt/TemperateCorner/temperate-tiered-fir/StaticMeshes/temperate-tiered-fir")
        : TEXT("/Game/Mattekar/Rendition/WorldArt/TemperateCorner/temperate-green-fir/StaticMeshes/temperate-green-fir"));
    if (!Crown) { return false; }
    const FBoxSphereBounds OldBounds = Original->GetBounds(), NewBounds = Crown->GetBounds();
    const double OldTop = OldBounds.Origin.Z + OldBounds.BoxExtent.Z;
    const double NewTop = NewBounds.Origin.Z + NewBounds.BoxExtent.Z;
    if (OldTop <= 0 || NewTop <= 0 || NewBounds.BoxExtent.X <= 0 || NewBounds.BoxExtent.Y <= 0)
    { return false; }
    TArray<FTransform> OriginalTransforms;
    OriginalTransforms.Reserve(Component.GetInstanceCount());
    for (int32 Index = 0; Index < Component.GetInstanceCount(); ++Index)
    {
        FTransform Transform;
        if (!Component.GetInstanceTransform(Index, Transform, false)) { return false; }
        OriginalTransforms.Add(Transform);
    }
    // Keep the exact source mesh and instance transforms for camera traces.
    // The client continues to own all character collision and gameplay physics.
    UInstancedStaticMeshComponent* Collision =
        NewObject<UInstancedStaticMeshComponent>(Component.GetOwner(), NAME_None, RF_Transient);
    Collision->SetupAttachment(Component.GetAttachParent());
    Collision->SetMobility(Component.GetMobility());
    Collision->SetRelativeTransform(Component.GetRelativeTransform());
    Collision->SetStaticMesh(Original);
    for (int32 Slot = 0; Slot < Component.GetNumMaterials(); ++Slot)
    { Collision->SetMaterial(Slot, Component.GetMaterial(Slot)); }
    Collision->SetCollisionProfileName(Component.GetCollisionProfileName());
    Collision->SetCollisionObjectType(Component.GetCollisionObjectType());
    Collision->SetCollisionResponseToChannels(Component.GetCollisionResponseToChannels());
    Collision->SetCollisionEnabled(Component.GetCollisionEnabled());
    Collision->SetGenerateOverlapEvents(false);
    Collision->SetCanEverAffectNavigation(false);
    Collision->SetVisibility(false);
    Collision->SetCastShadow(false);
    Collision->ComponentTags.Add(AcUtil::CameraProxyTag);
    Collision->RegisterComponent();
    Collision->AddInstances(OriginalTransforms, false, false, false);

    // Registered static components refuse mesh changes. Re-register around the
    // one-time presentation swap, and keep the source intact if it is rejected.
    Component.UnregisterComponent();
    if (!Component.SetStaticMesh(Crown))
    {
        Component.RegisterComponent();
        Collision->DestroyComponent();
        return false;
    }
    Component.EmptyOverrideMaterials();
    Component.SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Component.ComponentTags.Add(TEXT("HoltburgTreeCrown"));
    Component.ComponentTags.Add(AcUtil::NoCameraCollisionTag);
    const double WidthFit=(Landblock & 255)==0xB2 ? 1.0 : 1.45;
    const FVector Fit(WidthFit * OldBounds.BoxExtent.X / NewBounds.BoxExtent.X,
        WidthFit * OldBounds.BoxExtent.Y / NewBounds.BoxExtent.Y, OldTop / NewTop);
    for (int32 Index = 0; Index < OriginalTransforms.Num(); ++Index)
    {
        FTransform Visual = OriginalTransforms[Index];
        Visual.MultiplyScale3D(Fit);
        Component.UpdateInstanceTransform(Index, Visual, false, false, true);
    }
    Component.RegisterComponent();
    UE_LOG(LogAcWorldStream, Log, TEXT("Holtburg tree crowns: block=%04X surface=%08X count=%d; source collision retained"),
        Landblock, Surface, OriginalTransforms.Num());
    return true;
}

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcHoltburgTreeScopeTest, "Mattekar.WorldArt.HoltburgTreeScope",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcHoltburgTreeScopeTest::RunTest(const FString&)
{
    TestTrue(TEXT("Town source tree"), AcHoltburgTrees::IsEligible(0xA9B4, 0x080011C7, 2));
    TestTrue(TEXT("North skyline"), AcHoltburgTrees::IsEligible(0xA9B3, 0x080011B1, 2));
    TestTrue(TEXT("Across-valley ridge"), AcHoltburgTrees::IsEligible(0xA8B2, 0x080011C7, 2));
    TestFalse(TEXT("Beyond ridge"), AcHoltburgTrees::IsEligible(0xA8B1, 0x080011C7, 2));
    TestFalse(TEXT("Other region"), AcHoltburgTrees::IsEligible(0xAEAD, 0x080011C7, 2));
    TestFalse(TEXT("Other surface"), AcHoltburgTrees::IsEligible(0xA9B4, 0x0800157E, 2));
    TestFalse(TEXT("Classic"), AcHoltburgTrees::IsEligible(0xA9B4, 0x080011C7, 0));
    TestFalse(TEXT("Restored"), AcHoltburgTrees::IsEligible(0xA9B4, 0x080011C7, 1));
    return true;
}
#endif
