#include "AcCragstoneStructures.h"
#include "AcTownDecorationAssets.h"
#include "AcHoltburgPresentationComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "StaticMeshResources.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEmpyreanTowerTest, "Mattekar.Cragstone.EmpyreanTower",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcEmpyreanTowerTest::RunTest(const FString& Parameters)
{
	using AcCragstoneStructures::EFamily;
	TestEqual(TEXT("Adjacent room is outside this family"), AcCragstoneStructures::FamilyFor(0x04050007), EFamily::None);
	TestTrue(TEXT("Exterior carries weather"), AcCragstoneStructures::HasWeather(0x010014C3));
	TestFalse(TEXT("Native interior stays dry"), AcCragstoneStructures::HasWeather(0x04050000));
	int32 Totals[4] = {0, 0, 0, 0};
	for (const FSoftObjectPath& Path : AcCragstoneStructures::AssetPaths(EFamily::Tower))
	{
		UObject* Asset = Path.TryLoad();
		if (!TestNotNull(*Path.ToString(), Asset)) { return false; }
		if (UStaticMesh* Mesh = Cast<UStaticMesh>(Asset))
		{
			const FStaticMeshRenderData* Render = Mesh->GetRenderData();
			if (!TestNotNull(TEXT("Saved render data"), Render) ||
				!TestEqual(TEXT("Four authored LODs"), Render->LODResources.Num(), 4)) { return false; }
			for (int32 Level = 0; Level < 4; ++Level)
			{
				Totals[Level] += Render->LODResources[Level].GetNumTriangles();
				TestEqual(TEXT("One material section per mesh"), Render->LODResources[Level].Sections.Num(), 1);
			}
		}
	}
	TestTrue(TEXT("Close detail stays within the tower budget"), Totals[0] > 0 && Totals[0] < 135000);
	TestTrue(TEXT("Far geometry removes at least ninety percent"), Totals[3] > 0 && Totals[3] < Totals[0] / 10);
	for (int32 Level = 1; Level < 4; ++Level)
	{
		TestTrue(TEXT("Total geometry decreases with distance"), Totals[Level] < Totals[Level - 1]);
	}
	UStaticMesh* Native = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("Native stand-in"), Native)) { return false; }
	UWorld::InitializationValues Initialization;
	Initialization.AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
		.CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false).CreateFXSystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false, NAME_None, nullptr,
		true, ERHIFeatureLevel::Num, &Initialization);
	if (!TestNotNull(TEXT("Isolated tower world"), World)) { return false; }
	GEngine->CreateNewWorldContext(World->WorldType).SetCurrentWorld(World);
	ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
	for (uint32 Identity : {0x010014C3u, 0x04050000u, 0x04050006u, 0x020004C8u, 0x020004CAu})
	{
		TestTrue(TEXT("Any landblock preloads the tower bundle"), AcTownDecorationAssets::RequiredSets(0x1234, Identity)
			.Contains(AcTownDecorationAssets::ESet::EmpyreanTower));
		AActor* Owner = World->SpawnActor<AActor>();
		UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Owner);
		Owner->SetRootComponent(Source);
		Source->SetMobility(EComponentMobility::Movable);
		Source->SetStaticMesh(Native);
		Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Source->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
		Source->RegisterComponent();
		Owner->SetActorTransform(FTransform(FRotator(0, 137, 0), FVector(3000000, -2300000, 2600)));
		UMaterialInterface* Original = Source->GetMaterial(0);
		const TArray<UStaticMeshComponent*> Pieces = AcCragstoneStructures::Attach(*Source, Identity);
		UAcHoltburgPresentationComponent* Presentation = Owner->FindComponentByClass<UAcHoltburgPresentationComponent>();
		if (!TestNotNull(TEXT("Saved presentation owner"), Presentation)) { return false; }
		Presentation->Present(true);
		if (Identity == 0x010014C3)
		{
			TestEqual(TEXT("Four saved meshes replace preview batches"), Pieces.Num(), 4);
			TestFalse(TEXT("Native shell is hidden"), Source->IsVisible());
			for (const UStaticMeshComponent* Piece : Pieces)
			{
				TestTrue(TEXT("Saved geometry follows the rotated native pivot"), Piece->GetComponentTransform().Equals(Source->GetComponentTransform()));
				TestTrue(TEXT("Replacement is visible"), Piece->IsVisible());
				TestEqual(TEXT("Visual does not block the pawn"), Piece->GetCollisionResponseToChannel(ECC_Pawn), ECR_Ignore);
			}
		}
		else
		{
			TestTrue(TEXT("Cells and stairs retain native geometry"), Pieces.IsEmpty() && Source->IsVisible());
			TestTrue(TEXT("Native surfaces receive sanctuary stone"), Source->GetMaterial(0) != Original);
		}
		TestTrue(TEXT("Native mesh and collision remain authoritative"), Source->GetStaticMesh() == Native &&
			Source->GetCollisionResponseToChannel(ECC_Pawn) == ECR_Block);
		TestTrue(TEXT("Repeat attachment adds nothing"), AcCragstoneStructures::Attach(*Source, Identity).IsEmpty());
		Presentation->Present(false);
		TestTrue(TEXT("Classic restores native presentation"), Source->IsVisible() && Source->GetMaterial(0) == Original);
		for (const UStaticMeshComponent* Piece : Pieces)
		{
			TestFalse(TEXT("Classic hides the saved geometry"), Piece->IsVisible());
		}
	}
	return true;
}

#endif
