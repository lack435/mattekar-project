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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSanctuaryFloatingBridgesTest, "Mattekar.Cragstone.SanctuaryFloatingBridges",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSanctuaryFloatingBridgesTest::RunTest(const FString& Parameters)
{
	TArray<UStaticMesh*> Meshes;
	for (const FSoftObjectPath& Path : AcCragstoneStructures::AssetPaths(AcCragstoneStructures::EFamily::FloatingBridge))
	{
		UStaticMesh* Mesh = Cast<UStaticMesh>(Path.TryLoad());
		if (!TestNotNull(*Path.ToString(), Mesh)) { return false; }
		const FStaticMeshRenderData* Render = Mesh->GetRenderData();
		if (!TestNotNull(TEXT("Saved bridge render data"), Render)) { return false; }
		if (!TestEqual(TEXT("Four authored LODs"), Render->LODResources.Num(), 4)) { return false; }
		TestTrue(TEXT("Small near mesh"), Render->LODResources[0].GetNumTriangles() <= 2500);
		TestEqual(TEXT("Coarse presentation query body"), Mesh->LODForCollision, 3);
		for (int32 Level = 0; Level < 4; ++Level)
		{
			TestEqual(TEXT("One section per bridge"), Render->LODResources[Level].Sections.Num(), 1);
			if (Level > 0)
			{
				TestTrue(TEXT("Distance reduces geometry"), Render->LODResources[Level].GetNumTriangles() <
					Render->LODResources[Level - 1].GetNumTriangles());
			}
		}
		Meshes.Add(Mesh);
	}
	if (!TestEqual(TEXT("Both saved variants preload"), Meshes.Num(), 2)) { return false; }
	TestTrue(TEXT("One shared stone finish"), Meshes[0]->GetMaterial(0) == Meshes[1]->GetMaterial(0));
	TestTrue(TEXT("End posts are independent"), AcCragstoneStructures::FamilyFor(0x01002A03) != AcCragstoneStructures::EFamily::FloatingBridge);
	for (const uint32 Identity : {0x010029F7u, 0x010029F8u})
	{
		TestTrue(TEXT("Global direct-gfx preload"), AcTownDecorationAssets::RequiredSets(0x1234, Identity)
			.Contains(AcTownDecorationAssets::ESet::FloatingSanctuaryBridges));
		TestTrue(TEXT("Exterior weather"), AcCragstoneStructures::HasWeather(Identity));
		const FString Name = Identity == 0x010029F7 ? TEXT("SM_level") : TEXT("SM_slope");
		UStaticMesh** Match = Meshes.FindByPredicate([&Name](const UStaticMesh* Mesh) { return Mesh->GetName() == Name; });
		UStaticMesh* Expected = Match ? *Match : nullptr;
		if (!TestNotNull(TEXT("Named bridge variant"), Expected)) { return false; }
		UWorld::InitializationValues Initialization;
		Initialization.AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
			.CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false).CreateFXSystem(false);
		UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false, NAME_None, nullptr,
			true, ERHIFeatureLevel::Num, &Initialization);
		if (!TestNotNull(TEXT("Isolated bridge world"), World)) { return false; }
		GEngine->CreateNewWorldContext(World->WorldType).SetCurrentWorld(World);
		ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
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
		UMaterialInterface* Finish = Expected->GetMaterial(0);
		SetSavedMeshSlot(*Expected, 0, nullptr);
		const TArray<UStaticMeshComponent*> Missing = AcCragstoneStructures::Attach(*Source, Identity);
		SetSavedMeshSlot(*Expected, 0, Finish);
		TestTrue(TEXT("Incomplete bridge stays native and retryable"), Missing.IsEmpty() && Source->IsVisible() &&
			!Source->ComponentHasTag(TEXT("CragstoneAuthoredBound")));
		const TArray<UStaticMeshComponent*> Pieces = AcCragstoneStructures::Attach(*Source, Identity);
		if (!TestEqual(TEXT("One complete saved bridge attaches"), Pieces.Num(), 1)) { return false; }
		UStaticMeshComponent* Piece = Pieces[0];
		TestTrue(TEXT("Correct level or sloping variant"), Piece->GetStaticMesh() == Expected);
		UAcHoltburgPresentationComponent* Presentation = Owner->FindComponentByClass<UAcHoltburgPresentationComponent>();
		if (!TestNotNull(TEXT("Bridge presentation owner"), Presentation)) { return false; }
		Presentation->Present(true);
		TestTrue(TEXT("Remastered display"), !Source->IsVisible() && Piece->IsVisible());
		TestTrue(TEXT("Far rotated frame retains fit"), Piece->GetComponentTransform().Equals(Source->GetComponentTransform()));
		TestEqual(TEXT("Automatic distance LODs"), Piece->ForcedLodModel, 0);
		TestTrue(TEXT("Presentation ignores pawn collision"), Piece->GetCollisionResponseToChannel(ECC_Pawn) == ECR_Ignore);
		TestTrue(TEXT("Native mesh and pawn collision survive"), Source->GetStaticMesh() == Native &&
			Source->GetCollisionEnabled() == ECollisionEnabled::QueryOnly && Source->GetCollisionResponseToChannel(ECC_Pawn) == ECR_Block);
		TestTrue(TEXT("Repeated attachment is idempotent"), AcCragstoneStructures::Attach(*Source, Identity).IsEmpty());
		Presentation->Present(false);
		TestTrue(TEXT("Classic restores native display"), Source->IsVisible() && Source->GetMaterial(0) == Original && !Piece->IsVisible());
	}
	return true;
}

#endif
