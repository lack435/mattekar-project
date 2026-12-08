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
#include "AcSavedMeshSlotTestHelpers.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCourtyardPavingTest, "Mattekar.Cragstone.CourtyardPaving",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCourtyardPavingTest::RunTest(const FString& Parameters)
{
	for (const FSoftObjectPath& Path : AcCragstoneStructures::AssetPaths(AcCragstoneStructures::EFamily::CourtyardPaving))
	{
		if (!TestNotNull(*Path.ToString(), Path.TryLoad())) { return false; }
	}
	UStaticMesh* Native = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	UStaticMesh* Paving = LoadObject<UStaticMesh>(nullptr,
		TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/CourtyardPaving/SM_courtyard_paving.SM_courtyard_paving"));
	if (!TestNotNull(TEXT("Native stand-in"), Native) || !TestNotNull(TEXT("Saved paving"), Paving)) { return false; }
	UWorld::InitializationValues Initialization;
	Initialization.AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
		.CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false).CreateFXSystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false, NAME_None, nullptr,
		true, ERHIFeatureLevel::Num, &Initialization);
	if (!TestNotNull(TEXT("Isolated source world"), World)) { return false; }
	GEngine->CreateNewWorldContext(World->WorldType).SetCurrentWorld(World);
	ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
	UMaterialInterface* Finish = Paving->GetMaterial(0);
	ON_SCOPE_EXIT { SetSavedMeshSlot(*Paving, 0, Finish); };
	for (uint32 Identity : {0x010011C6u, 0x02000429u})
	{
		TestTrue(TEXT("Every placement preloads the bundle"), AcTownDecorationAssets::RequiredSets(0x1444, Identity)
			.Contains(AcTownDecorationAssets::ESet::SanctuaryCourtyardPaving));
		TestTrue(TEXT("Mesh and setup receive exterior weather"), AcCragstoneStructures::HasWeather(Identity));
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
		TestTrue(TEXT("Unrelated identity rejected"), AcCragstoneStructures::Attach(*Source, 0x010011C7).IsEmpty());
		SetSavedMeshSlot(*Paving, 0, nullptr);
		TestTrue(TEXT("Incomplete bundle rejected"), AcCragstoneStructures::Attach(*Source, Identity).IsEmpty());
		TestTrue(TEXT("Rejected owner unchanged"), Source->IsVisible() && Source->GetMaterial(0) == Original &&
			!Source->ComponentHasTag(TEXT("CragstoneAuthoredBound")));
		SetSavedMeshSlot(*Paving, 0, Finish);
		const TArray<UStaticMeshComponent*> Pieces = AcCragstoneStructures::Attach(*Source, Identity);
		if (!TestEqual(TEXT("One saved dressing attaches"), Pieces.Num(), 1)) { return false; }
		UStaticMeshComponent* Piece = Pieces[0];
		UAcHoltburgPresentationComponent* Presentation = Owner->FindComponentByClass<UAcHoltburgPresentationComponent>();
		if (!TestNotNull(TEXT("Presentation owner"), Presentation)) { return false; }
		Presentation->Present(true);
		TestTrue(TEXT("Native continuous slab and collision retained"), Source->IsVisible() &&
			Source->GetStaticMesh() == Native && Source->GetCollisionEnabled() == ECollisionEnabled::QueryOnly &&
			Source->GetCollisionResponseToChannel(ECC_Pawn) == ECR_Block);
		TestTrue(TEXT("Saved stones visible in the native frame"), Piece->IsVisible() &&
			Piece->GetComponentTransform().Equals(Source->GetComponentTransform()));
		TestEqual(TEXT("Automatic LODs"), Piece->ForcedLodModel, 0);
		TestEqual(TEXT("Dressing ignores pawn"), Piece->GetCollisionResponseToChannel(ECC_Pawn), ECR_Ignore);
		TestFalse(TEXT("Dressing adds no GI capture"), Piece->bAffectDynamicIndirectLighting);
		TestFalse(TEXT("Dressing adds no distance field"), Piece->bAffectDistanceFieldLighting);
		TestTrue(TEXT("Attachment is idempotent"), AcCragstoneStructures::Attach(*Source, Identity).IsEmpty());
		Presentation->Present(false);
		TestTrue(TEXT("Classic restores original slab finish"), Source->IsVisible() && Source->GetMaterial(0) == Original);
		TestFalse(TEXT("Classic hides dressing"), Piece->IsVisible());
		Presentation->Present(true);
		TestTrue(TEXT("Remastered restores dressing"), Piece->IsVisible());
	}
	return true;
}
#endif
