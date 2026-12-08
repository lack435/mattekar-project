#include "AcCragstoneStructures.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "StaticMeshResources.h"
#include "AcSavedMeshSlotTestHelpers.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFloatingSanctuaryTowerTest, "Mattekar.Cragstone.FloatingTower",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFloatingSanctuaryTowerTest::RunTest(const FString& Parameters)
{
	using AcCragstoneStructures::EFamily;
	TestTrue(TEXT("Global preload for floating exterior"), AcTownDecorationAssets::RequiredSets(0x1234, 0x01001776)
		.Contains(AcTownDecorationAssets::ESet::FloatingSanctuaryTower));
	TestTrue(TEXT("Exterior carries weather"), AcCragstoneStructures::HasWeather(0x01001776));
	TestEqual(TEXT("Ground tower retains its family"), AcCragstoneStructures::FamilyFor(0x010014C3), EFamily::Tower);
	TestEqual(TEXT("Shared stairs retain their family"), AcCragstoneStructures::FamilyFor(0x020004C8), EFamily::Tower);
	TestEqual(TEXT("Room cells retain their existing owners"), AcCragstoneStructures::FamilyFor(0x04230000), EFamily::None);
	TestEqual(TEXT("Adjacent exterior is excluded"), AcCragstoneStructures::FamilyFor(0x01001775), EFamily::None);
	TArray<UStaticMesh*> Meshes;
	int32 Totals[4] = {0, 0, 0, 0};
	for (const FSoftObjectPath& Path : AcTownDecorationAssets::Paths(AcTownDecorationAssets::ESet::FloatingSanctuaryTower))
	{
		UStaticMesh* Mesh = Cast<UStaticMesh>(Path.TryLoad());
		if (!TestNotNull(*Path.ToString(), Mesh)) { return false; }
		Meshes.Add(Mesh);
		const FStaticMeshRenderData* Render = Mesh->GetRenderData();
		if (!TestNotNull(TEXT("Saved render data"), Render) ||
			!TestEqual(TEXT("Four authored levels"), Render->LODResources.Num(), 4)) { return false; }
		for (int32 Level = 0; Level < 4; ++Level)
		{
			Totals[Level] += Render->LODResources[Level].GetNumTriangles();
			TestEqual(TEXT("Single section"), Render->LODResources[Level].Sections.Num(), 1);
		}
	}
	if (!TestEqual(TEXT("Complete six-mesh bundle"), Meshes.Num(), 6)) { return false; }
	TestTrue(TEXT("Close geometry stays within budget"), Totals[0] > 0 && Totals[0] < 190000);
	TestTrue(TEXT("Far geometry removes ninety percent"), Totals[3] > 0 && Totals[3] < Totals[0] / 10);
	for (int32 Level = 1; Level < 4; ++Level)
	{
		TestTrue(TEXT("Geometry decreases with distance"), Totals[Level] < Totals[Level - 1]);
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
	auto MakeSource = [&]()
	{
		AActor* Owner = World->SpawnActor<AActor>();
		UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Owner);
		Owner->SetRootComponent(Source);
		Source->SetMobility(EComponentMobility::Movable);
		Source->SetStaticMesh(Native);
		Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Source->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
		Source->RegisterComponent();
		Owner->SetActorTransform(FTransform(FRotator(0, 137, 0), FVector(3000000, -2300000, 2600)));
		return Source;
	};
	UStaticMeshComponent* Source = MakeSource();
	UMaterialInterface* Original = Source->GetMaterial(0);
	const TArray<UStaticMeshComponent*> Pieces = AcCragstoneStructures::Attach(*Source, 0x01001776);
	UAcHoltburgPresentationComponent* Presentation = Source->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>();
	if (!TestNotNull(TEXT("Presentation owner"), Presentation) ||
		!TestEqual(TEXT("Six saved pieces replace the audition"), Pieces.Num(), 6)) { return false; }
	Presentation->Present(true);
	TestFalse(TEXT("Remastered hides the native shell"), Source->IsVisible());
	for (const UStaticMeshComponent* Piece : Pieces)
	{
		TestTrue(TEXT("Native pivot and rotation preserved"), Piece->GetComponentTransform().Equals(Source->GetComponentTransform()));
		TestTrue(TEXT("Saved geometry visible"), Piece->IsVisible());
		TestEqual(TEXT("Visual does not block the pawn"), Piece->GetCollisionResponseToChannel(ECC_Pawn), ECR_Ignore);
	}
	TestTrue(TEXT("Native collision and mesh preserved"), Source->GetStaticMesh() == Native &&
		Source->GetCollisionResponseToChannel(ECC_Pawn) == ECR_Block);
	TestTrue(TEXT("Repeat attachment is idempotent"), AcCragstoneStructures::Attach(*Source, 0x01001776).IsEmpty());
	Presentation->Present(false);
	TestTrue(TEXT("Classic restores the native shell"), Source->IsVisible() && Source->GetMaterial(0) == Original);
	for (const UStaticMeshComponent* Piece : Pieces)
	{
		TestFalse(TEXT("Classic hides saved geometry"), Piece->IsVisible());
	}
	UStaticMeshComponent* Room = MakeSource();
	TestTrue(TEXT("Room partition remains untouched"), AcCragstoneStructures::Attach(*Room, 0x04230000).IsEmpty() &&
		Room->IsVisible() && Room->GetStaticMesh() == Native && Room->GetMaterial(0) == Original);
	// A missing finish must retain the entire native presentation, not a partial tower.
	UStaticMesh* Incomplete = Meshes.Last();
	UMaterialInterface* Finish = Incomplete->GetMaterial(0);
	ON_SCOPE_EXIT { SetSavedMeshSlot(*Incomplete, 0, Finish); };
	SetSavedMeshSlot(*Incomplete, 0, nullptr);
	UStaticMeshComponent* Fallback = MakeSource();
	TestTrue(TEXT("Incomplete bundle keeps the native shell"), AcCragstoneStructures::Attach(*Fallback, 0x01001776).IsEmpty() &&
		Fallback->IsVisible() && Fallback->GetMaterial(0) == Original);
	return true;
}

#endif
