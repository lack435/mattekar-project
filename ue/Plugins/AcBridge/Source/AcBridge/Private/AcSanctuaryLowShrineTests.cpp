#include "AcCragstoneStructures.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "AcSavedMeshSlotTestHelpers.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSanctuaryLowShrineTest, "Mattekar.Cragstone.SanctuaryLowShrine",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSanctuaryLowShrineTest::RunTest(const FString&)
{
	for (uint32 Identity : {0x0100110Au, 0x01001115u})
	{
		TestTrue(TEXT("Both exterior identities preload globally"), AcTownDecorationAssets::RequiredSets(0x1234, Identity)
			.Contains(AcTownDecorationAssets::ESet::SanctuaryLowShrine));
	}
	for (const uint32 Other : {0x01001116u, 0x03E40000u, 0x03E50000u, 0x03E50002u, 0x03E5001Bu})
	{
		TestTrue(TEXT("Variant and rooms retain their own owners"), AcCragstoneStructures::FamilyFor(Other) != AcCragstoneStructures::EFamily::LowShrine);
	}
	const TArray<FSoftObjectPath> Paths = AcCragstoneStructures::AssetPaths(AcCragstoneStructures::EFamily::LowShrine);
	if (!TestEqual(TEXT("Exterior, fitted rooms and shared surface bindings"), Paths.Num(), 5)) { return false; }
	UStaticMesh* Mesh = Cast<UStaticMesh>(Paths[0].TryLoad());
	if (!TestNotNull(TEXT("Saved shrine"), Mesh)) { return false; }
	TestEqual(TEXT("Coarse presentation query body"), Mesh->LODForCollision, 3);
	UWorld::InitializationValues Initialization;
	Initialization.AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
		.CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false).CreateFXSystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false, NAME_None, nullptr,
		true, ERHIFeatureLevel::Num, &Initialization);
	if (!TestNotNull(TEXT("Isolated shrine world"), World)) { return false; }
	GEngine->CreateNewWorldContext(World->WorldType).SetCurrentWorld(World);
	ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
	for (uint32 ExteriorIdentity : {0x0100110Au, 0x01001115u})
	{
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
		const TArray<UStaticMeshComponent*> Missing = AcCragstoneStructures::Attach(*Source, ExteriorIdentity);
		SetSavedMeshSlot(*Mesh, 0, Finish);
		TestTrue(TEXT("Missing finish preserves native and permits retry"), Missing.IsEmpty() && Source->IsVisible() &&
			!Source->ComponentHasTag(TEXT("CragstoneAuthoredBound")));
		const TArray<UStaticMeshComponent*> Pieces = AcCragstoneStructures::Attach(*Source, ExteriorIdentity);
		if (!TestEqual(TEXT("Complete saved shrine attaches"), Pieces.Num(), 1)) { return false; }
		UStaticMeshComponent* Piece = Pieces[0];
		UAcHoltburgPresentationComponent* Presentation = Owner->FindComponentByClass<UAcHoltburgPresentationComponent>();
		if (!TestNotNull(TEXT("Shared presentation owner"), Presentation)) { return false; }
		Presentation->Present(true);
		TestTrue(TEXT("Remastered display uses saved shrine"), !Source->IsVisible() && Piece->IsVisible() && Piece->GetStaticMesh() == Mesh);
		TestTrue(TEXT("Rotated distant frame retains fit"), Piece->GetComponentTransform().Equals(Source->GetComponentTransform()));
		TestEqual(TEXT("Automatic distance LODs"), Piece->ForcedLodModel, 0);
		TestTrue(TEXT("Visual leaves native gameplay collision"), Piece->GetCollisionResponseToChannel(ECC_Pawn) == ECR_Ignore &&
			Source->GetStaticMesh() == Native && Source->GetCollisionEnabled() == ECollisionEnabled::QueryOnly &&
			Source->GetCollisionResponseToChannel(ECC_Pawn) == ECR_Block);
		TestTrue(TEXT("Repeated attachment is idempotent"), AcCragstoneStructures::Attach(*Source, ExteriorIdentity).IsEmpty());
		Presentation->Present(false);
		TestTrue(TEXT("Classic restores native source"), Source->IsVisible() && Source->GetMaterial(0) == Original && !Piece->IsVisible());
	}
	return true;
}

#endif
