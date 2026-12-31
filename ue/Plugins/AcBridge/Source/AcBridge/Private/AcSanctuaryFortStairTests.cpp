#include "AcCragstoneStructures.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcHoltburgPresentationComponent.h"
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSanctuaryFortStairTest,
	"Mattekar.Cragstone.SanctuaryFortStairTransition",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSanctuaryFortStairTest::RunTest(const FString&)
{
	constexpr uint32 Identity = 0x03E2000B;
	TestEqual(TEXT("Exact stair transition uses the shared stone owner"), AcCragstoneStructures::FamilyFor(Identity),
		AcCragstoneStructures::EFamily::Hilltop);
	TestEqual(TEXT("Neighbouring earthen room keeps its separate finish owner"), AcCragstoneStructures::FamilyFor(0x03E2000C),
		AcCragstoneStructures::EFamily::Earthen);
	UMaterialInterface* Stone = LoadObject<UMaterialInterface>(nullptr,
		TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Hilltop/M_2.M_2"));
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	// The presentation only takes loaded assets, so the test loads both finishes it expects.
	UMaterialInterface* Rock = LoadObject<UMaterialInterface>(nullptr,
		TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Shelter/M_Shaft.M_Shaft"));
	if (!TestNotNull(TEXT("Shaft rock"), Rock)) { return false; }
	if (!TestNotNull(TEXT("Shared stone finish"), Stone) || !TestNotNull(TEXT("Test source"), Cube)) { return false; }
	UStaticMesh* Native = DuplicateObject<UStaticMesh>(Cube, GetTransientPackage());
	UMaterialInterface* Original = Native->GetMaterial(0);
	UWorld::InitializationValues Initialization;
	Initialization.AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
		.CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false).CreateFXSystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false, NAME_None, nullptr,
		true, ERHIFeatureLevel::Num, &Initialization);
	if (!TestNotNull(TEXT("Isolated stair world"), World)) { return false; }
	GEngine->CreateNewWorldContext(World->WorldType).SetCurrentWorld(World);
	ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
	AActor* Actor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Source);
	Source->SetStaticMesh(Native);
	Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	Source->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
	Source->RegisterComponent();
	const TArray<uint32> Surfaces = {0x08000756, 0x08000757, 0x080006C1, 0x08000233};
	TestTrue(TEXT("Missing semantic material slot keeps the source native"),
		AcCragstoneStructures::Attach(*Source, Identity, &Surfaces).IsEmpty() &&
		!Actor->FindComponentByClass<UAcHoltburgPresentationComponent>());
	// Material order is deliberately different from palette index three.
	Native->GetStaticMaterials() = {FStaticMaterial(Original, TEXT("trim")),
		FStaticMaterial(Original, TEXT("surface_0x08000233"))};
	TArray<uint32> Other = Surfaces; Other[0] = 0x08000233; Other[3] = 0x080001F7;
	const TArray<uint32> Short = {0x08000233};
	const TArray<uint32>* Palettes[] = {nullptr, &Short, &Other};
	for (const TArray<uint32>* Palette : Palettes)
	{
		TestTrue(TEXT("Absent, short or different actual masonry stays native"),
			AcCragstoneStructures::Attach(*Source, Identity, Palette).IsEmpty() &&
			!Actor->FindComponentByClass<UAcHoltburgPresentationComponent>() && Source->GetMaterial(1) == Original);
	}
	TestTrue(TEXT("Finish-only transition adds no mesh"), AcCragstoneStructures::Attach(*Source, Identity, &Surfaces).IsEmpty());
	UAcHoltburgPresentationComponent* Owner = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>();
	if (!TestNotNull(TEXT("Shared presentation owner"), Owner)) { return false; }
	Owner->Present(true);
	TestTrue(TEXT("Only the mapped masonry material changes"), Source->GetMaterial(1) == Stone && Source->GetMaterial(0) == Original);
	TestTrue(TEXT("Native geometry, visibility and collision survive"), Source->GetStaticMesh() == Native && Source->IsVisible() &&
		Source->GetCollisionEnabled() == ECollisionEnabled::QueryOnly && Source->GetCollisionResponseToChannel(ECC_Pawn) == ECR_Block);
	TArray<UStaticMeshComponent*> Meshes; Actor->GetComponents(Meshes);
	TArray<UPointLightComponent*> Lights; Actor->GetComponents(Lights);
	TestTrue(TEXT("No added geometry or light"), Meshes.Num() == 1 && Lights.IsEmpty());
	TestTrue(TEXT("Repeated attach keeps the same owner"), AcCragstoneStructures::Attach(*Source, Identity, &Surfaces).IsEmpty() &&
		Actor->FindComponentByClass<UAcHoltburgPresentationComponent>() == Owner);
	Owner->Present(false);
	TestTrue(TEXT("Classic restores both original materials"), Source->GetMaterial(0) == Original && Source->GetMaterial(1) == Original);
	Owner->Present(true);
	TestTrue(TEXT("Remastered reapplies only the masonry finish"), Source->GetMaterial(0) == Original && Source->GetMaterial(1) == Stone);

	// The hilltop's own entry takes the same shared stone.
	AActor* Entry = World->SpawnActor<AActor>();
	UStaticMeshComponent* EntrySource = NewObject<UStaticMeshComponent>(Entry);
	Entry->SetRootComponent(EntrySource);
	EntrySource->SetStaticMesh(Cube);
	EntrySource->RegisterComponent();
	AcCragstoneStructures::Attach(*EntrySource, 0x03F40004);
	UAcHoltburgPresentationComponent* EntryOwner = Entry->FindComponentByClass<UAcHoltburgPresentationComponent>();
	if (!TestNotNull(TEXT("Hilltop entry owner"), EntryOwner)) { return false; }
	EntryOwner->Present(true);
	TestEqual(TEXT("Hilltop entry stone"), GetNameSafe(EntrySource->GetMaterial(0)), FString(TEXT("M_2")));

	// A stair shaft is dark rock beside masonry steps: each slot takes its own (#9215).
	for (uint32 ShaftIdentity : {0x03DF0001u, 0x03E20014u})
	{
		UStaticMesh* ShaftMesh = DuplicateObject<UStaticMesh>(Cube, GetTransientPackage());
		ShaftMesh->GetStaticMaterials() = {FStaticMaterial(Original, TEXT("surface_0x08000790")),
			FStaticMaterial(Original, TEXT("surface_0x080006B1"))};
		AActor* Shaft = World->SpawnActor<AActor>();
		UStaticMeshComponent* ShaftSource = NewObject<UStaticMeshComponent>(Shaft);
		Shaft->SetRootComponent(ShaftSource);
		ShaftSource->SetStaticMesh(ShaftMesh);
		ShaftSource->RegisterComponent();
		AcCragstoneStructures::Attach(*ShaftSource, ShaftIdentity);
		UAcHoltburgPresentationComponent* ShaftOwner = Shaft->FindComponentByClass<UAcHoltburgPresentationComponent>();
		if (!TestNotNull(TEXT("Shaft owner"), ShaftOwner)) { return false; }
		ShaftOwner->Present(true);
		TestEqual(TEXT("Shaft walls are rock"), GetNameSafe(ShaftSource->GetMaterial(0)), FString(TEXT("M_Shaft")));
		TestEqual(TEXT("Shaft steps are masonry"), GetNameSafe(ShaftSource->GetMaterial(1)), FString(TEXT("M_2")));
	}
	return true;
}
#endif
