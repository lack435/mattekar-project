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
#include "StaticMeshResources.h"
#include "UObject/Package.h"
#include "AcSavedMeshSlotTestHelpers.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSanctuaryDropWatchtowerTest, "Mattekar.Cragstone.DropWatchtower",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSanctuaryDropWatchtowerTest::RunTest(const FString& Parameters)
{
	using AcTownDecorationAssets::ESet;
	TestTrue(TEXT("Exterior requests complete preload"), AcTownDecorationAssets::RequiredSets(0x1234, 0x01003131)
		.Contains(ESet::SanctuaryDropWatchtower));
	TestTrue(TEXT("Basement requests complete preload"), AcTownDecorationAssets::RequiredSets(0x1234, 0x057C0002)
		.Contains(ESet::SanctuaryDropWatchtower));
	TestTrue(TEXT("Exterior weather"), AcCragstoneStructures::HasWeather(0x01003131));
	TestFalse(TEXT("Sheltered basement"), AcCragstoneStructures::HasWeather(0x057C0002));
	TestEqual(TEXT("Donor route remains separate"), AcCragstoneStructures::FamilyFor(0x01001106), AcCragstoneStructures::EFamily::Watchtower);
	TArray<UStaticMesh*> Meshes;
	for (const FSoftObjectPath& Path : AcTownDecorationAssets::Paths(ESet::SanctuaryDropWatchtower))
	{
		UObject* Asset = Path.TryLoad();
		if (!TestNotNull(*Path.ToString(), Asset)) { return false; }
		if (UStaticMesh* Mesh = Cast<UStaticMesh>(Asset))
		{
			Meshes.Add(Mesh);
			if (!TestEqual(TEXT("Four saved levels"), Mesh->GetRenderData()->LODResources.Num(), 4)) { return false; }
		}
	}
	if (!TestEqual(TEXT("Eight complete parts"), Meshes.Num(), 8)) { return false; }
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("Native stand-in"), Cube)) { return false; }
	UStaticMesh* Native = DuplicateObject<UStaticMesh>(Cube, GetTransientPackage());
	UMaterialInterface* Original = Cube->GetMaterial(0);
	// The floor is deliberately last: material order does not identify its role.
	Native->SetStaticMaterials({FStaticMaterial(Original, TEXT("surface_0x080004D4")),
		FStaticMaterial(Original, TEXT("surface_0x08000232")), FStaticMaterial(Original, TEXT("surface_0x080001F7"))});
	UWorld::InitializationValues Initialization;
	Initialization.AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
		.CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false).CreateFXSystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false, NAME_None, nullptr,
		true, ERHIFeatureLevel::Num, &Initialization);
	if (!TestNotNull(TEXT("Isolated test world"), World)) { return false; }
	GEngine->CreateNewWorldContext(World->WorldType).SetCurrentWorld(World);
	ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
	auto MakeSource = [&]()
	{
		AActor* Owner = World->SpawnActor<AActor>();
		UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Owner);
		Owner->SetRootComponent(Source);
		Source->SetStaticMesh(Native);
		Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Source->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
		Source->RegisterComponent();
		return Source;
	};
	UStaticMeshComponent* Exterior = MakeSource();
	const TArray<UStaticMeshComponent*> ExteriorParts = AcCragstoneStructures::Attach(*Exterior, 0x01003131);
	UAcHoltburgPresentationComponent* ExteriorOwner = Exterior->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>();
	if (!TestNotNull(TEXT("Exterior presentation"), ExteriorOwner) || !TestEqual(TEXT("Saved exterior"), ExteriorParts.Num(), 1)) { return false; }
	ExteriorOwner->Present(true);
	TestFalse(TEXT("Native exterior hidden"), Exterior->IsVisible());
	ExteriorOwner->Present(false);
	TestTrue(TEXT("Classic restores exterior"), Exterior->IsVisible());
	TArray<uint32> Surfaces = {0x080004D4, 0x080001F7, 0x08000232, 0x080001C9, 0x080000DF, 0x080000DF};
	UStaticMeshComponent* Basement = MakeSource();
	const TArray<UStaticMeshComponent*> BasementParts = AcCragstoneStructures::Attach(*Basement, 0x057C0002, &Surfaces);
	UAcHoltburgPresentationComponent* BasementOwner = Basement->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>();
	if (!TestNotNull(TEXT("Basement presentation"), BasementOwner) || !TestEqual(TEXT("Five basement parts"), BasementParts.Num(), 5)) { return false; }
	BasementOwner->Present(true);
	TestTrue(TEXT("Native cell retains camera containment"), Basement->IsVisible() && !Basement->bHiddenInGame && Basement->GetStaticMesh() == Native);
	TestTrue(TEXT("Native traversal retained"), Basement->GetCollisionEnabled() == ECollisionEnabled::QueryOnly && Basement->GetCollisionResponseToChannel(ECC_Pawn) == ECR_Block);
	UMaterialInterface* Mask = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/Sanctuary/M_NativeHidden.M_NativeHidden"));
	TestTrue(TEXT("Floor identified by slot name"), Basement->GetMaterial(2) == Mask && Basement->GetMaterial(0) != Mask);
	for (const UStaticMeshComponent* Piece : BasementParts)
	{
		TestTrue(TEXT("Cell owns its fitted mesh"), Piece->GetAttachParent() == Basement && Piece->GetComponentTransform().Equals(Basement->GetComponentTransform()));
		TestEqual(TEXT("Visual cannot block the player"), Piece->GetCollisionResponseToChannel(ECC_Pawn), ECR_Ignore);
	}
	BasementOwner->Present(false);
	TestTrue(TEXT("Classic restores every material"), Basement->GetMaterial(0) == Original && Basement->GetMaterial(1) == Original && Basement->GetMaterial(2) == Original);
	Surfaces[2] = 0x08000001;
	UStaticMeshComponent* Other = MakeSource();
	TestTrue(TEXT("Other finish stays native"), AcCragstoneStructures::Attach(*Other, 0x057C0002, &Surfaces).IsEmpty() &&
		!Other->ComponentHasTag(TEXT("CragstoneAuthoredBound")) && Other->GetMaterial(0) == Original);
	UStaticMesh* Incomplete = Meshes.Last();
	UMaterialInterface* Finish = Incomplete->GetMaterial(0);
	const bool bWasDirty = Incomplete->GetOutermost()->IsDirty();
	ON_SCOPE_EXIT { SetSavedMeshSlot(*Incomplete, 0, Finish); Incomplete->GetOutermost()->SetDirtyFlag(bWasDirty); };
	SetSavedMeshSlot(*Incomplete, 0, nullptr);
	UStaticMeshComponent* Fallback = MakeSource();
	TestTrue(TEXT("Missing basement part keeps the exterior native too"), AcCragstoneStructures::Attach(*Fallback, 0x01003131).IsEmpty() &&
		Fallback->IsVisible() && !Fallback->ComponentHasTag(TEXT("CragstoneAuthoredBound")));
	return true;
}

#endif
