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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSanctuaryFloatingPostsTest, "Mattekar.Cragstone.SanctuaryFloatingPosts",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSanctuaryFloatingPostsTest::RunTest(const FString& Parameters)
{
	constexpr uint32 Identity = 0x01002A03;
	const TArray<FSoftObjectPath> Paths = AcCragstoneStructures::AssetPaths(AcCragstoneStructures::EFamily::FloatingPost);
	if (!TestEqual(TEXT("One saved post preloads"), Paths.Num(), 1)) { return false; }
	UStaticMesh* Mesh = Cast<UStaticMesh>(Paths[0].TryLoad());
	if (!TestNotNull(TEXT("Saved post"), Mesh)) { return false; }
	const FStaticMeshRenderData* Render = Mesh->GetRenderData();
	if (!TestNotNull(TEXT("Saved post render data"), Render)) { return false; }
	if (!TestEqual(TEXT("Four authored LODs"), Render->LODResources.Num(), 4)) { return false; }
	const int32 Counts[] = {2064, 1152, 336, 144};
	for (int32 Level = 0; Level < 4; ++Level)
	{
		TestEqual(TEXT("Saved post triangles"), Render->LODResources[Level].GetNumTriangles(), Counts[Level]);
		TestEqual(TEXT("One opaque section"), Render->LODResources[Level].Sections.Num(), 1);
	}
	TestEqual(TEXT("Coarse presentation query body"), Mesh->LODForCollision, 3);
	TestTrue(TEXT("Exact post family"), AcCragstoneStructures::FamilyFor(Identity) == AcCragstoneStructures::EFamily::FloatingPost);
	for (const uint32 Neighbor : {0x010029F7u, 0x010029F8u, 0x010029FFu, 0x01002A06u})
	{
		TestTrue(TEXT("Other floating pieces are independent"), AcCragstoneStructures::FamilyFor(Neighbor) != AcCragstoneStructures::EFamily::FloatingPost);
	}
	TestTrue(TEXT("Global direct-gfx preload"), AcTownDecorationAssets::RequiredSets(0x1234, Identity)
		.Contains(AcTownDecorationAssets::ESet::FloatingSanctuaryPosts));
	TestTrue(TEXT("Exterior weather"), AcCragstoneStructures::HasWeather(Identity));
	UWorld::InitializationValues Initialization;
	Initialization.AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
		.CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false).CreateFXSystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false, NAME_None, nullptr,
		true, ERHIFeatureLevel::Num, &Initialization);
	if (!TestNotNull(TEXT("Isolated post world"), World)) { return false; }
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
	UMaterialInterface* Finish = Mesh->GetMaterial(0);
	SetSavedMeshSlot(*Mesh, 0, nullptr);
	const TArray<UStaticMeshComponent*> Missing = AcCragstoneStructures::Attach(*Source, Identity);
	SetSavedMeshSlot(*Mesh, 0, Finish);
	TestTrue(TEXT("Incomplete post stays native and retryable"), Missing.IsEmpty() && Source->IsVisible() &&
		!Source->ComponentHasTag(TEXT("CragstoneAuthoredBound")));
	const TArray<UStaticMeshComponent*> Pieces = AcCragstoneStructures::Attach(*Source, Identity);
	if (!TestEqual(TEXT("One complete saved post attaches"), Pieces.Num(), 1)) { return false; }
	UStaticMeshComponent* Piece = Pieces[0];
	UAcHoltburgPresentationComponent* Presentation = Owner->FindComponentByClass<UAcHoltburgPresentationComponent>();
	if (!TestNotNull(TEXT("Post presentation owner"), Presentation)) { return false; }
	Presentation->Present(true);
	TestTrue(TEXT("Remastered display"), !Source->IsVisible() && Piece->IsVisible() && Piece->GetStaticMesh() == Mesh);
	TestTrue(TEXT("Far rotated frame retains fit"), Piece->GetComponentTransform().Equals(Source->GetComponentTransform()));
	TestEqual(TEXT("Automatic distance LODs"), Piece->ForcedLodModel, 0);
	TestTrue(TEXT("Presentation ignores pawn collision"), Piece->GetCollisionResponseToChannel(ECC_Pawn) == ECR_Ignore);
	TestTrue(TEXT("Native mesh and pawn collision survive"), Source->GetStaticMesh() == Native &&
		Source->GetCollisionEnabled() == ECollisionEnabled::QueryOnly && Source->GetCollisionResponseToChannel(ECC_Pawn) == ECR_Block);
	TestTrue(TEXT("Repeated attachment is idempotent"), AcCragstoneStructures::Attach(*Source, Identity).IsEmpty());
	Presentation->Present(false);
	TestTrue(TEXT("Classic restores native display"), Source->IsVisible() && Source->GetMaterial(0) == Original && !Piece->IsVisible());
	return true;
}

#endif
