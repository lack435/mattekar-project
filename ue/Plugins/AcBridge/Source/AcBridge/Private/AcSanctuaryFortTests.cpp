#include "AcCragstoneStructures.h"
#include "AcTownDecorationAssets.h"
#include "AcHoltburgPresentationComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "StaticMeshResources.h"
#include "AcSavedMeshSlotTestHelpers.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSanctuaryFortTest, "Mattekar.Cragstone.SanctuaryFort",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSanctuaryFortTest::RunTest(const FString& Parameters)
{
	const TArray<FSoftObjectPath> Paths = AcCragstoneStructures::AssetPaths(AcCragstoneStructures::EFamily::Fort);
	if (!TestEqual(TEXT("Fourteen shared saved parts"), Paths.Num(), 14)) { return false; }
	for (const FSoftObjectPath& Path : Paths)
	{
		UStaticMesh* Mesh = Cast<UStaticMesh>(Path.TryLoad());
		if (!TestNotNull(*Path.ToString(), Mesh)) { return false; }
		const FStaticMeshRenderData* Render = Mesh->GetRenderData();
		if (!TestNotNull(TEXT("Saved fort render data"), Render) ||
			!TestEqual(TEXT("Four authored LODs"), Render->LODResources.Num(), 4)) { return false; }
		TestTrue(TEXT("Near part budget"), Render->LODResources[0].GetNumTriangles() <= 25000);
		TestTrue(TEXT("Far part budget"), Render->LODResources[3].GetNumTriangles() <= 2000);
		TestEqual(TEXT("Coarse presentation query mesh"), Mesh->LODForCollision, 3);
		for (int32 Level = 0; Level < 4; ++Level)
		{
			TestEqual(TEXT("One opaque section per part"), Render->LODResources[Level].Sections.Num(), 1);
			if (Level > 0)
			{
				TestTrue(TEXT("Distance reduces geometry"), Render->LODResources[Level].GetNumTriangles() <
					Render->LODResources[Level - 1].GetNumTriangles());
			}
		}
	}
	for (const uint32 Identity : {0x0100177Bu, 0x0100177Cu, 0x0100177Eu, 0x0100177Fu, 0x01001780u, 0x01000F67u,
		0x010017B9u, 0x010017BAu})
	{
		TestTrue(TEXT("Global direct-gfx preload"), AcTownDecorationAssets::RequiredSets(0x1234, Identity)
			.Contains(AcTownDecorationAssets::ESet::SanctuaryFort));
		TestTrue(TEXT("Exterior weather follows source"), AcCragstoneStructures::HasWeather(Identity));
	}
	TestTrue(TEXT("Neighbouring unsupported model stays native"), AcCragstoneStructures::FamilyFor(0x0100177D) == AcCragstoneStructures::EFamily::None);
	UWorld::InitializationValues Initialization;
	Initialization.AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
		.CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false).CreateFXSystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false, NAME_None, nullptr,
		true, ERHIFeatureLevel::Num, &Initialization);
	if (!TestNotNull(TEXT("Isolated fort world"), World)) { return false; }
	GEngine->CreateNewWorldContext(World->WorldType).SetCurrentWorld(World);
	ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
	struct FFortCase
	{
		uint32 Identity = 0;
		const TCHAR* FaultPath = nullptr;
		int32 ExpectedParts = 0;
	};
	const FFortCase Cases[] = {
		{0x0100177E, TEXT("Fort/SM_corner_red"), 2},
		{0x01001780, TEXT("Fort/SM_gateway_stone"), 1},
		{0x01000F67, TEXT("Fort/SM_platform_stone"), 1},
		{0x010017B9, TEXT("FracturedFort/SM_broken_red"), 2},
		{0x010017BA, TEXT("FracturedFort/SM_undercut_red"), 2},
	};
	for (const FFortCase& Variant : Cases)
	{
		const uint32 Identity = Variant.Identity;
		AActor* Owner = World->SpawnActor<AActor>();
		UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Owner);
		Owner->SetRootComponent(Source);
		Source->SetMobility(EComponentMobility::Movable);
		UStaticMesh* Native = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
		Source->SetStaticMesh(Native);
		Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Source->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
		Source->RegisterComponent();
		Owner->SetActorTransform(FTransform(FRotator(0, 137, 0), FVector(3000000, -2300000, 7000)));
		UMaterialInterface* Original = Source->GetMaterial(0);
		UStaticMesh* Fault = LoadObject<UStaticMesh>(nullptr, *(FString(TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/")) + Variant.FaultPath));
		if (!TestNotNull(TEXT("Fort part for missing-content check"), Fault)) { return false; }
		UMaterialInterface* Finish = Fault->GetMaterial(0);
		SetSavedMeshSlot(*Fault, 0, nullptr);
		const TArray<UStaticMeshComponent*> Missing = AcCragstoneStructures::Attach(*Source, Identity);
		SetSavedMeshSlot(*Fault, 0, Finish);
		TestTrue(TEXT("Incomplete bundle stays native and retryable"), Missing.IsEmpty() && Source->IsVisible() &&
			!Source->ComponentHasTag(TEXT("CragstoneAuthoredBound")));
		const TArray<UStaticMeshComponent*> Pieces = AcCragstoneStructures::Attach(*Source, Identity);
		if (!TestEqual(TEXT("Complete variant attaches"), Pieces.Num(), Variant.ExpectedParts)) { return false; }
		UAcHoltburgPresentationComponent* Presentation = Owner->FindComponentByClass<UAcHoltburgPresentationComponent>();
		if (!TestNotNull(TEXT("Fort presentation owner"), Presentation)) { return false; }
		Presentation->Present(true);
		TestFalse(TEXT("Native visual hidden under Remastered"), Source->IsVisible());
		for (UStaticMeshComponent* Piece : Pieces)
		{
			TestTrue(TEXT("Far rotated fit"), Piece->IsVisible() && Piece->GetComponentTransform().Equals(Source->GetComponentTransform()));
			TestEqual(TEXT("Automatic distance LODs"), Piece->ForcedLodModel, 0);
			TestTrue(TEXT("Presentation ignores pawn collision"), Piece->GetCollisionResponseToChannel(ECC_Pawn) == ECR_Ignore);
		}
		TestTrue(TEXT("Native gameplay mesh and collision survive"), Source->GetStaticMesh() == Native &&
			Source->GetCollisionEnabled() == ECollisionEnabled::QueryOnly && Source->GetCollisionResponseToChannel(ECC_Pawn) == ECR_Block);
		TestTrue(TEXT("Attachment is idempotent"), AcCragstoneStructures::Attach(*Source, Identity).IsEmpty());
		Presentation->Present(false);
		TestTrue(TEXT("Classic restores source"), Source->IsVisible() && Source->GetMaterial(0) == Original);
		for (UStaticMeshComponent* Piece : Pieces) { TestFalse(TEXT("Classic hides authored piece"), Piece->IsVisible()); }
	}
	return true;
}

#endif
