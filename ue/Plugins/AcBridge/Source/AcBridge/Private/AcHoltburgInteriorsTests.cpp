#include "AcHoltburgInteriors.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcCameraBodyTestHelpers.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "AcTownDecorationLoadTestHelpers.h"
#include "AcWorldStreamer.h"
#include "AcWorldSet.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/AssetManager.h"
#include "Engine/StaticMesh.h"
#include "Engine/StreamableManager.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Misc/AutomationTest.h"
#include "StaticMeshResources.h"

static void CheckGuardedFramingLods(FAutomationTestBase& Test, const UStaticMesh& Mesh, int32 MaxNearTriangles)
{
	const FStaticMeshRenderData* RenderData = Mesh.GetRenderData();
	if (!Test.TestNotNull(TEXT("Saved framing render data"), RenderData)) { return; }
	const auto& Lods = RenderData->LODResources;
	Test.TestTrue(TEXT("Guarded saved LODs (1 to 3)"), Lods.Num() >= 1 && Lods.Num() <= 3);
	if (Lods.IsEmpty()) { return; }
	const int32 NearTriangles = Lods[0].GetNumTriangles();
	Test.TestTrue(TEXT("Modest near geometry cost"), NearTriangles > 0 && NearTriangles < MaxNearTriangles);
	const int32 ExpectedSections = Lods[0].Sections.Num();
	for (int32 Index = 1; Index < Lods.Num(); ++Index)
	{
		Test.TestEqual(TEXT("Saved LOD preserves section count"), Lods[Index].Sections.Num(), ExpectedSections);
		Test.TestTrue(TEXT("Coarser LOD reduces triangles"),
			Lods[Index].GetNumTriangles() > 0 && Lods[Index].GetNumTriangles() < Lods[Index - 1].GetNumTriangles());
	}
	if (Lods.Num() == 1)
	{
		// The exterior-surface LOD guard drops coarse levels whose timber bevels flip normals;
		// only low-poly framing (e.g. SM_SmithUpperWing 924 tris, SM_SmithExterior 1736 tris) stays single-LOD.
		Test.TestTrue(TEXT("Single-LOD framing remains low-poly"), NearTriangles < 2000);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSmithUpperRoomTest,
    "Mattekar.Holtburg.SmithUpperRoom",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSmithUpperRoomTest::RunTest(const FString&)
{
    const TSharedPtr<FStreamableHandle> Prepared = LoadTownDecorationForTest(*this,
        AcTownDecorationAssets::Paths(AcTownDecorationAssets::ESet::Holtburg), TEXT("Holtburg town assets"));
    if (!Prepared) { return false; }
    UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
    if (!TestNotNull(TEXT("Preview world"), World)) { return false; }
    // Deliberately swap representative slot identities: the cell's tileset is
    // authoritative, not the material IDs baked into the shape's slot names.
    const FName Boards(TEXT("representative_boards")), Wall(TEXT("representative_wall"));
    for (uint32 Shape : {0x034F0001u, 0x034F0005u, 0x034F000Fu, 0x034E0001u})
    {
        AActor* Actor = World->SpawnActor<AActor>();
        auto* Source = NewObject<UStaticMeshComponent>(Actor);
        Actor->SetRootComponent(Source);
        auto* Original = NewObject<UStaticMesh>(Source);
        auto* OriginalMaterial = UMaterial::GetDefaultMaterial(MD_Surface);
        Original->GetStaticMaterials().Add(FStaticMaterial(OriginalMaterial, Wall));
        Original->GetStaticMaterials().Add(FStaticMaterial(OriginalMaterial, Boards));
        Source->SetStaticMesh(Original);
        Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
        Source->SetCollisionResponseToChannel(ECC_Camera, ECR_Block);
        Source->SetWorldTransform(FTransform(FRotator(0, 63, 0), FVector(14000, -2000, 400), FVector(.9999)));
        Source->RegisterComponent();
        const FTransform Transform = Source->GetComponentTransform();
        const auto* Body = Source->GetBodySetup();
        for (int32 Repeat = 0; Repeat < 2; ++Repeat)
        {
            AcHoltburgInteriors::AttachCell(*Source, Shape, {{Boards,0},{Wall,1}}, {0x0800032A,0x080007E2});
        }
        TInlineComponentArray<UStaticMeshComponent*> Parts(Actor);
        const bool bFramed = Shape == 0x034F0001 || Shape == 0x034F0005;
        TestEqual(TEXT("Only the two rooms get framing; repeat does not duplicate"), Parts.Num(), bFramed ? 2 : 1);
        auto* Owner = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>();
        if (TestNotNull(TEXT("Material owner"), Owner))
        {
            const FString ExpectedBoard = Shape == 0x034E0001 ? TEXT("M_Planks") : TEXT("M_SmithBoards");
            const FString ExpectedWall = bFramed ? TEXT("M_Plaster") : TEXT("M_Panel_8");
            const int32 BoardIndex = Owner->Slots.Find(1), WallIndex = Owner->Slots.Find(0);
            if (TestTrue(TEXT("Both slots are owned"), BoardIndex != INDEX_NONE && WallIndex != INDEX_NONE))
            {
                TestEqual(TEXT("Board treatment follows actual tileset slot"), Owner->Materials[BoardIndex]->GetName(), ExpectedBoard);
                TestEqual(TEXT("Only framed room walls lose painted diagonals"), Owner->Materials[WallIndex]->GetName(), ExpectedWall);
            }
        }
        TestTrue(TEXT("Original mesh and collision body retained"), Source->GetStaticMesh() == Original && Source->GetBodySetup() == Body);
        TestTrue(TEXT("Original transform retained"), Source->GetComponentTransform().Equals(Transform));
        TestEqual(TEXT("Collision retained"), Source->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
        TestEqual(TEXT("Camera response retained"), Source->GetCollisionResponseToChannel(ECC_Camera), ECR_Block);
        for (auto* Part : Parts)
        {
            if (Part == Source) { continue; }
            TestEqual(TEXT("Framing is visual only"), Part->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
            TestFalse(TEXT("Framing does not affect navigation"), Part->CanEverAffectNavigation());
            TestTrue(TEXT("Framing follows source pose"), Part->GetComponentTransform().Equals(Transform));
            const auto& Lods = Part->GetStaticMesh()->GetRenderData()->LODResources;
            CheckGuardedFramingLods(*this, *Part->GetStaticMesh(), 3000);
            TestEqual(TEXT("One shared oak section"), Lods[0].Sections.Num(), 1);
        }
        if (Owner)
        {
            Owner->Present(true);
            ExpectCameraBodies(*this, *Actor);
        }
    }
    World->DestroyWorld(false);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSmithExteriorTest,
    "Mattekar.Holtburg.SmithExterior",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSmithExteriorTest::RunTest(const FString&)
{
	const AcWorldSet::FScopedRetailWorldForTest RetailWorld;
    const TSharedPtr<FStreamableHandle> Prepared = LoadTownDecorationForTest(*this,
        AcTownDecorationAssets::Paths(AcTownDecorationAssets::ESet::Holtburg), TEXT("Holtburg town assets"));
    if (!Prepared) { return false; }
    UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
    if (!TestNotNull(TEXT("Preview world"), World)) { return false; }
    auto* Streamer = NewObject<UAcWorldStreamer>(World);
    for (bool bMatched : {true, false})
    {
        AActor* Actor = World->SpawnActor<AActor>();
        auto* Source = NewObject<UStaticMeshComponent>(Actor);
        Actor->SetRootComponent(Source);
        auto* Original = NewObject<UStaticMesh>(Source);
        auto* Default = UMaterial::GetDefaultMaterial(MD_Surface);
        for (int32 Slot = 0; Slot < 9; ++Slot) { Original->GetStaticMaterials().Add(FStaticMaterial(Default)); }
        Source->SetStaticMesh(Original);
        Source->ComponentTags.Add(TEXT("HoltburgBuildingShell"));
        Source->SetWorldLocation(FVector(3253184.29 + (bMatched ? 0 : 100), -3469204.201, 7112.5));
        Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
        Source->SetCollisionResponseToChannel(ECC_Camera, ECR_Block);
        Source->RegisterComponent();
        const FTransform Transform = Source->GetComponentTransform();
        const auto* Body = Source->GetBodySetup();
        auto* Detail = NewObject<UStaticMeshComponent>(Actor);
        Actor->AddInstanceComponent(Detail);
        Detail->SetupAttachment(Source);
        auto* Visual = NewObject<UStaticMesh>(Detail);
        for (int32 Slot = 0; Slot < 10; ++Slot) { Visual->GetStaticMaterials().Add(FStaticMaterial(Default)); }
        Detail->SetStaticMesh(Visual);
        Detail->ComponentTags.Add(TEXT("HoltburgBuildingDetail"));
        Detail->RegisterComponent();
        for (int32 Repeat = 0; Repeat < 2; ++Repeat) { Streamer->FinishHoltburgBuilding(*Source, bMatched ? 0x01000C1E : 0x01000C1F, 0xA9B4); }
        auto* Owner = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>();
        if (TestNotNull(TEXT("Presentation owner"), Owner))
        {
            const int32 Index = Owner->Slots.Find(9);
            if (TestTrue(TEXT("Frame section owned"), Index != INDEX_NONE))
            {
                TestEqual(TEXT("Exact prefab gets fitted framing; another model keeps generic framing"),
                    Owner->Materials[Index]->GetName(), bMatched ? FString(TEXT("M_Hidden")) : FString(TEXT("M_Joinery")));
                TestTrue(TEXT("Original material available for restoration"), Owner->OriginalMaterials[Index] == Default);
            }
        }
        int32 Count = 0;
        for (auto* Part : TInlineComponentArray<UStaticMeshComponent*>(Actor))
        {
            if (!Part->GetStaticMesh() || Part->GetStaticMesh()->GetName() != TEXT("SM_SmithExterior")) { continue; }
            ++Count;
            TestEqual(TEXT("Fitted oak has no collision"), Part->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
            TestFalse(TEXT("No overlaps"), Part->GetGenerateOverlapEvents());
            TestFalse(TEXT("No navigation"), Part->CanEverAffectNavigation());
            const auto& Lods = Part->GetStaticMesh()->GetRenderData()->LODResources;
            CheckGuardedFramingLods(*this, *Part->GetStaticMesh(), 3000);
            TestEqual(TEXT("One oak section"), Lods[0].Sections.Num(), 1);
        }
        TestEqual(TEXT("Only the matched building gets one fitted assembly"), Count, bMatched ? 1 : 0);
        TestTrue(TEXT("Source mesh and collision retained"), Source->GetStaticMesh() == Original && Source->GetBodySetup() == Body);
        TestTrue(TEXT("Source pose retained"), Source->GetComponentTransform().Equals(Transform));
        TestEqual(TEXT("Source camera response retained"), Source->GetCollisionResponseToChannel(ECC_Camera), ECR_Block);
        if (Owner)
        {
            Owner->Present(true);
            ExpectCameraBodies(*this, *Actor);
        }
    }
    World->DestroyWorld(false);
    return !HasAnyErrors();
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFletcherUpperRoomTest,
    "Mattekar.Holtburg.FletcherUpperRoom",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFletcherUpperRoomTest::RunTest(const FString&)
{
    const TSharedPtr<FStreamableHandle> Prepared = LoadTownDecorationForTest(*this,
        AcTownDecorationAssets::Paths(AcTownDecorationAssets::ESet::Holtburg), TEXT("Holtburg town assets"));
    if (!Prepared) { return false; }
    UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
    if (!TestNotNull(TEXT("Preview world"), World)) { return false; }
    for (uint32 Shape : {0x02FB0004u, 0x02FB0003u, 0x02FC0004u})
    {
        AActor* Actor = World->SpawnActor<AActor>();
        auto* Source = NewObject<UStaticMeshComponent>(Actor);
        Actor->SetRootComponent(Source);
        auto* Original = NewObject<UStaticMesh>(Source);
        Original->GetStaticMaterials().Add(FStaticMaterial(UMaterial::GetDefaultMaterial(MD_Surface), TEXT("plaster")));
        Original->GetStaticMaterials().Add(FStaticMaterial(UMaterial::GetDefaultMaterial(MD_Surface), TEXT("boards")));
        Source->SetStaticMesh(Original);
        Source->SetWorldTransform(FTransform(FRotator(0, 180, 0), FVector(1000, -1000, 6600)));
        Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
        Source->SetCollisionResponseToChannel(ECC_Camera, ECR_Block);
        Source->RegisterComponent();
        const auto Transform = Source->GetComponentTransform();
        const auto* Body = Source->GetBodySetup();
        for (int32 Repeat = 0; Repeat < 2; ++Repeat)
        {
            AcHoltburgInteriors::AttachCell(*Source, Shape,
                {{TEXT("boards"), 0}, {TEXT("plaster"), 1}}, {0x0800032A, 0x0800074E});
        }
        auto* Owner = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>();
        if (TestNotNull(TEXT("Material owner"), Owner))
        {
            const int32 FloorIndex = Owner->Slots.Find(1);
            if (TestTrue(TEXT("Floor is owned"), FloorIndex != INDEX_NONE))
            {
                TestEqual(TEXT("Only fletcher upper floor follows the landing grain"),
                    Owner->Materials[FloorIndex]->GetName(),
                    FString(Shape == 0x02FB0004 ? TEXT("M_FletcherFloor") : TEXT("M_Planks")));
            }
        }
        TInlineComponentArray<UStaticMeshComponent*> Parts(Actor);
        TestEqual(TEXT("Exact upper room match, no duplicates"), Parts.Num(), Shape == 0x02FB0004 ? 2 : 1);
        TestTrue(TEXT("Original mesh, collision and pose retained"), Source->GetStaticMesh() == Original &&
            Source->GetBodySetup() == Body && Source->GetComponentTransform().Equals(Transform));
        TestEqual(TEXT("Source collision retained"), Source->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
        TestEqual(TEXT("Camera response retained"), Source->GetCollisionResponseToChannel(ECC_Camera), ECR_Block);
        for (auto* Part : Parts)
        {
            if (Part == Source) { continue; }
            TestEqual(TEXT("Framing asset"), Part->GetStaticMesh()->GetName(), FString(TEXT("SM_FletcherUpper")));
            TestEqual(TEXT("Framing is visual only"), Part->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
            TestFalse(TEXT("No overlaps"), Part->GetGenerateOverlapEvents());
            TestFalse(TEXT("No navigation"), Part->CanEverAffectNavigation());
            TestTrue(TEXT("Follows source pose"), Part->GetComponentTransform().Equals(Transform));
            const auto& Lods = Part->GetStaticMesh()->GetRenderData()->LODResources;
            CheckGuardedFramingLods(*this, *Part->GetStaticMesh(), 3000);
            TestEqual(TEXT("One shared oak section"), Lods[0].Sections.Num(), 1);
        }
        if (Owner)
        {
            Owner->Present(true);
            ExpectCameraBodies(*this, *Actor);
        }
    }
    World->DestroyWorld(false);
    return !HasAnyErrors();
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTailorRoomsTest,
    "Mattekar.Holtburg.TailorRooms",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTailorRoomsTest::RunTest(const FString&)
{
    const TSharedPtr<FStreamableHandle> Prepared = LoadTownDecorationForTest(*this,
        AcTownDecorationAssets::Paths(AcTownDecorationAssets::ESet::Holtburg), TEXT("Holtburg town assets"));
    if (!Prepared) { return false; }
    UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
    if (!TestNotNull(TEXT("Preview world"), World)) { return false; }
    // Room, stairwell connector, unrelated shape: material coordinates must
    // continue through connectors without attaching a second room assembly.
    for (uint32 Shape : {0x02F90007u, 0x02F90006u, 0x02F9000Fu, 0x02F80007u})
    {
        AActor* Actor = World->SpawnActor<AActor>();
        auto* Source = NewObject<UStaticMeshComponent>(Actor);
        Actor->SetRootComponent(Source);
        auto* Original = NewObject<UStaticMesh>(Source);
        auto* Default = UMaterial::GetDefaultMaterial(MD_Surface);
        Original->GetStaticMaterials().Add(FStaticMaterial(Default, TEXT("wall")));
        Original->GetStaticMaterials().Add(FStaticMaterial(Default, TEXT("boards")));
        Source->SetStaticMesh(Original);
        Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
        Source->SetCollisionResponseToChannel(ECC_Camera, ECR_Block);
        Source->SetWorldTransform(FTransform(FRotator(0, 180, 0), FVector(1000, -2000, 6600)));
        Source->RegisterComponent();
        const auto Transform = Source->GetComponentTransform();
        const auto* Body = Source->GetBodySetup();
        for (int32 Repeat = 0; Repeat < 2; ++Repeat)
        {
            AcHoltburgInteriors::AttachCell(*Source, Shape,
                {{TEXT("boards"), 0}, {TEXT("wall"), 1}}, {0x0800032A, 0x080007D6});
        }
        auto* Owner = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>();
        if (TestNotNull(TEXT("Material owner"), Owner))
        {
            const int32 Index = Owner->Slots.Find(1);
            if (TestTrue(TEXT("Actual board slot owned"), Index != INDEX_NONE))
            {
                TestEqual(TEXT("Room and landing connector share the board mapping"),
                    Owner->Materials[Index]->GetName(), FString(Shape == 0x02F80007 ? TEXT("M_Planks") : TEXT("M_TailorBoards")));
            }
            const int32 WallIndex = Owner->Slots.Find(0);
            if (TestTrue(TEXT("Actual wall slot owned"), WallIndex != INDEX_NONE))
            {
                const TCHAR* Expected = Shape == 0x02F90006 ? TEXT("M_Joinery") :
                    (Shape == 0x02F80007 ? TEXT("M_Panel_10") : TEXT("M_TailorWalls"));
                TestEqual(TEXT("Door reveals get oak, room walls get wainscot"),
                    Owner->Materials[WallIndex]->GetName(), FString(Expected));
            }
        }
        TInlineComponentArray<UStaticMeshComponent*> Parts(Actor);
        TestEqual(TEXT("One assembly per framed room; no connector duplicates"), Parts.Num(), Shape == 0x02F90007 ? 2 : 1);
        TestTrue(TEXT("Retained mesh, body and pose"), Source->GetStaticMesh() == Original &&
            Source->GetBodySetup() == Body && Source->GetComponentTransform().Equals(Transform));
        TestEqual(TEXT("Retained source collision"), Source->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
        TestEqual(TEXT("Retained camera response"), Source->GetCollisionResponseToChannel(ECC_Camera), ECR_Block);
        for (auto* Part : Parts)
        {
            if (Part == Source) { continue; }
            TestEqual(TEXT("Room assembly"), Part->GetStaticMesh()->GetName(), FString(TEXT("SM_TailorUpperNorth")));
            TestEqual(TEXT("Visual framing has no collision"), Part->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
            TestFalse(TEXT("No navigation"), Part->CanEverAffectNavigation());
            TestTrue(TEXT("Follows the source frame"), Part->GetComponentTransform().Equals(Transform));
            CheckGuardedFramingLods(*this, *Part->GetStaticMesh(), 3000);
        }
        if (Owner)
        {
            Owner->Present(true);
            ExpectCameraBodies(*this, *Actor);
        }
    }
    World->DestroyWorld(false);
    return !HasAnyErrors();
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMageRoomsTest,
    "Mattekar.Holtburg.MageRooms",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMageRoomsTest::RunTest(const FString&)
{
    const TSharedPtr<FStreamableHandle> Prepared = LoadTownDecorationForTest(*this,
        AcTownDecorationAssets::Paths(AcTownDecorationAssets::ESet::Holtburg), TEXT("Holtburg town assets"));
    if (!Prepared) { return false; }
    UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
    if (!TestNotNull(TEXT("Preview world"), World)) { return false; }
    // Room, stairwell connector, unrelated shape: material coordinates must
    // continue through connectors without attaching a second room assembly.
    for (uint32 Shape : {0x02FA0005u, 0x02FA0007u, 0x02FA0008u, 0x02FC0005u})
    {
        AActor* Actor = World->SpawnActor<AActor>();
        auto* Source = NewObject<UStaticMeshComponent>(Actor);
        Actor->SetRootComponent(Source);
        auto* Original = NewObject<UStaticMesh>(Source);
        auto* Default = UMaterial::GetDefaultMaterial(MD_Surface);
        Original->GetStaticMaterials().Add(FStaticMaterial(Default, TEXT("wall")));
        Original->GetStaticMaterials().Add(FStaticMaterial(Default, TEXT("boards")));
        Source->SetStaticMesh(Original);
        Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
        Source->SetCollisionResponseToChannel(ECC_Camera, ECR_Block);
        Source->SetWorldTransform(FTransform(FRotator(0, 180, 0), FVector(1000, -2000, 6600)));
        Source->RegisterComponent();
        const auto Transform = Source->GetComponentTransform();
        const auto* Body = Source->GetBodySetup();
        for (int32 Repeat = 0; Repeat < 2; ++Repeat)
        {
            AcHoltburgInteriors::AttachCell(*Source, Shape,
                {{TEXT("boards"), 0}, {TEXT("wall"), 1}}, {0x080006E8, 0x080007D6});
        }
        auto* Owner = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>();
        if (TestNotNull(TEXT("Material owner"), Owner))
        {
            const int32 Index = Owner->Slots.Find(1);
            if (TestTrue(TEXT("Actual board slot owned"), Index != INDEX_NONE))
            {
                TestEqual(TEXT("Room and landing connector share the board mapping"),
                    Owner->Materials[Index]->GetName(), FString(Shape == 0x02FC0005 ? TEXT("M_Planks") :
                        (Shape == 0x02FA0007 ? TEXT("M_Joinery") : TEXT("M_MageBoards"))));
            }
            const int32 WallIndex = Owner->Slots.Find(0);
            if (TestTrue(TEXT("Actual wall slot owned"), WallIndex != INDEX_NONE))
            {
                const TCHAR* Expected = Shape == 0x02FA0007 ? TEXT("M_Joinery") :
                    (Shape == 0x02FC0005 ? TEXT("M_Panel_10") : TEXT("M_MageWalls"));
                TestEqual(TEXT("Door reveals get oak, room walls get wainscot"),
                    Owner->Materials[WallIndex]->GetName(), FString(Expected));
            }
        }
        TInlineComponentArray<UStaticMeshComponent*> Parts(Actor);
        TestEqual(TEXT("One assembly per framed room; no connector duplicates"), Parts.Num(), Shape == 0x02FA0005 ? 2 : 1);
        TestTrue(TEXT("Retained mesh, body and pose"), Source->GetStaticMesh() == Original &&
            Source->GetBodySetup() == Body && Source->GetComponentTransform().Equals(Transform));
        TestEqual(TEXT("Retained source collision"), Source->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
        TestEqual(TEXT("Retained camera response"), Source->GetCollisionResponseToChannel(ECC_Camera), ECR_Block);
        for (auto* Part : Parts)
        {
            if (Part == Source) { continue; }
            TestEqual(TEXT("Room assembly"), Part->GetStaticMesh()->GetName(), FString(TEXT("SM_MageMiddle")));
            TestEqual(TEXT("Visual framing has no collision"), Part->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
            TestFalse(TEXT("No navigation"), Part->CanEverAffectNavigation());
            TestFalse(TEXT("No overlap events"), Part->GetGenerateOverlapEvents());
            TestTrue(TEXT("Follows the source frame"), Part->GetComponentTransform().Equals(Transform));
            CheckGuardedFramingLods(*this, *Part->GetStaticMesh(), 3000);
        }
        if (Owner)
        {
            Owner->Present(true);
            ExpectCameraBodies(*this, *Actor);
        }
    }
    World->DestroyWorld(false);
    return !HasAnyErrors();
}
#endif
