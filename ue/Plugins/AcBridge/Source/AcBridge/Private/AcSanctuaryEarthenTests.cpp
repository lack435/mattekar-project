#include "AcCragstoneStructures.h"
#include "AcSanctuaryEarthen.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSanctuaryEarthenTest,
	"Mattekar.Cragstone.SanctuaryEarthenRooms",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSanctuaryEarthenTest::RunTest(const FString&)
{
	const TArray<FSoftObjectPath> Paths = AcSanctuaryEarthen::AssetPaths();
	TArray<UMaterialInterface*> Finishes;
	for (const FSoftObjectPath& Path : Paths)
	{
		if (!TestNotNull(TEXT("Complete saved earthen bundle"), Path.TryLoad())) { return false; }
	}
	for (const TCHAR* Name : {TEXT("M_Earth"), TEXT("M_Rock"), TEXT("M_Ground")})
	{
		Finishes.Add(LoadObject<UMaterialInterface>(nullptr, *(FString(
			TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/SanctuaryEarthen/")) + Name)));
	}
	TestTrue(TEXT("Earthen assets are asynchronously requested by exact room identity"),
		AcTownDecorationAssets::RequiredSets(0x8179, 0x03E2000E).Contains(AcTownDecorationAssets::ESet::SanctuaryEarthen));
	TestEqual(TEXT("Neighbouring masonry keeps its generated owner"), AcCragstoneStructures::FamilyFor(0x03E2000F),
		AcCragstoneStructures::EFamily::None);
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("Test native mesh"), Cube)) { return false; }
	UMaterialInterface* Original = Cube->GetMaterial(0);
	UWorld::InitializationValues Initialization;
	Initialization.AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
		.CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false).CreateFXSystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false, NAME_None, nullptr,
		true, ERHIFeatureLevel::Num, &Initialization);
	if (!TestNotNull(TEXT("Isolated earthen room world"), World)) { return false; }
	GEngine->CreateNewWorldContext(World->WorldType).SetCurrentWorld(World);
	ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
	TArray<uint32> Surfaces; Surfaces.Init(0, 12);
	Surfaces[9] = 0x08000790; Surfaces[10] = 0x0800027B; Surfaces[11] = 0x08000372;
	for (uint32 Identity : {0x03E2000Eu, 0x03E20006u})
	{
		const bool bRoom = Identity == 0x03E2000E;
		UStaticMesh* Native = DuplicateObject<UStaticMesh>(Cube, GetTransientPackage());
		Native->GetStaticMaterials() = {
			FStaticMaterial(Original, TEXT("surface_0x08000372")),
			FStaticMaterial(Original, TEXT("surface_0x08000790")),
			FStaticMaterial(Original, TEXT("missing-rock")), FStaticMaterial(Original, TEXT("trim"))};
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
		Actor->SetRootComponent(Source); Source->SetStaticMesh(Native);
		Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Source->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block); Source->RegisterComponent();
		TestTrue(TEXT("Absent actual palette does not claim a source"), AcSanctuaryEarthen::Attach(*Source, Identity, nullptr).IsEmpty() &&
			!Actor->FindComponentByClass<UAcHoltburgPresentationComponent>());
		TArray<uint32> Other = Surfaces; Other[0] = 0x08000790; Other[9] = 0x08000374;
		AcSanctuaryEarthen::Attach(*Source, Identity, &Other);
		TestTrue(TEXT("Unused matching finish cannot select a different actual palette"),
			!Actor->FindComponentByClass<UAcHoltburgPresentationComponent>() && Source->GetMaterial(1) == Original);
		if (bRoom)
		{
			AcSanctuaryEarthen::Attach(*Source, Identity, &Surfaces);
			TestTrue(TEXT("Missing last semantic slot preserves every original material atomically"),
				!Actor->FindComponentByClass<UAcHoltburgPresentationComponent>() && Source->GetMaterial(0) == Original && Source->GetMaterial(1) == Original);
		}
		Native->GetStaticMaterials()[2].MaterialSlotName = TEXT("surface_0x0800027B");
		if (bRoom)
		{
			UStaticMesh* Join = LoadObject<UStaticMesh>(nullptr,
				TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/SanctuaryEarthen/SM_03E2000E_join"));
			if (!TestNotNull(TEXT("Saved rounded join"), Join)) { return false; }
			UMaterialInterface* JoinFinish = Join->GetStaticMaterials()[0].MaterialInterface;
			Join->GetStaticMaterials()[0].MaterialInterface = nullptr;
			AcSanctuaryEarthen::Attach(*Source, Identity, &Surfaces);
			TestTrue(TEXT("An incomplete last part preserves the complete native source"),
				!Actor->FindComponentByClass<UAcHoltburgPresentationComponent>() && Source->GetMaterial(1) == Original);
			Join->GetStaticMaterials()[0].MaterialInterface = JoinFinish;
		}
		const TArray<UStaticMeshComponent*> Additions = AcCragstoneStructures::Attach(*Source, Identity, &Surfaces);
		TestEqual(TEXT("Complete authored cell parts"), Additions.Num(), bRoom ? 4 : 2);
		UAcHoltburgPresentationComponent* Owner = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>();
		if (!TestNotNull(TEXT("Shared presentation owner"), Owner)) { return false; }
		Owner->Present(true);
		TestTrue(TEXT("Actual roles map independently of native material order"), Source->GetMaterial(1) == Finishes[0] &&
			Source->GetMaterial(0) == (bRoom ? Finishes[2] : Original) && Source->GetMaterial(2) == (bRoom ? Finishes[1] : Original) &&
			Source->GetMaterial(3) == Original);
		TestTrue(TEXT("Native geometry, visibility and collision survive"), Source->GetStaticMesh() == Native && Source->IsVisible() &&
			Source->GetCollisionEnabled() == ECollisionEnabled::QueryOnly && Source->GetCollisionResponseToChannel(ECC_Pawn) == ECR_Block);
		TArray<UStaticMeshComponent*> Meshes; Actor->GetComponents(Meshes);
		TArray<UPointLightComponent*> Lights; Actor->GetComponents(Lights);
		TestTrue(TEXT("Only the admitted geometry, no added light"), Meshes.Num() == 1 + Additions.Num() && Lights.IsEmpty());
		for (UStaticMeshComponent* Addition : Additions)
		{
			TestEqual(TEXT("Four authored distance levels"), Addition->GetStaticMesh()->GetNumLODs(), 4);
			TestEqual(TEXT("Automatic distance selection"), Addition->ForcedLodModel, 0);
			TestTrue(TEXT("Added surfaces do not block gameplay"),
				Addition->GetCollisionResponseToChannel(ECC_Pawn) == ECR_Ignore);
		}
		AcSanctuaryEarthen::Attach(*Source, Identity, &Surfaces);
		TestTrue(TEXT("Repeated attachment keeps the existing owner"), Actor->FindComponentByClass<UAcHoltburgPresentationComponent>() == Owner);
		Owner->Present(false);
		for (int32 Index = 0; Index < 4; ++Index) { TestTrue(TEXT("Classic restores every original material"), Source->GetMaterial(Index) == Original); }
		for (UStaticMeshComponent* Addition : Additions) { TestFalse(TEXT("Classic hides authored detail"), Addition->IsVisible()); }
		Owner->Present(true);
		TestTrue(TEXT("Remastered returns to the earthen finish"), Source->GetMaterial(1) == Finishes[0]);
	}
	return true;
}
#endif
