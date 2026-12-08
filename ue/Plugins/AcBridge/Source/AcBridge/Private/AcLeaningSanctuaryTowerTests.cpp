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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLeaningSanctuaryTowerTest, "Mattekar.Cragstone.LeaningTower",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLeaningSanctuaryTowerTest::RunTest(const FString& Parameters)
{
	using AcCragstoneStructures::EFamily;
	TestTrue(TEXT("Global exterior preload"), AcTownDecorationAssets::RequiredSets(0x1234, 0x01001777)
		.Contains(AcTownDecorationAssets::ESet::LeaningSanctuaryTower));
	TestTrue(TEXT("Interior paving preload"), AcTownDecorationAssets::RequiredSets(0x1234, 0x04240005)
		.Contains(AcTownDecorationAssets::ESet::LeaningSanctuaryTower));
	TestTrue(TEXT("Exterior carries weather"), AcCragstoneStructures::HasWeather(0x01001777));
	TestFalse(TEXT("Room stays sheltered"), AcCragstoneStructures::HasWeather(0x04240005));
	TestEqual(TEXT("Floating tower keeps its route"), AcCragstoneStructures::FamilyFor(0x01001776), EFamily::FloatingTower);
	TestEqual(TEXT("Adjacent room excluded"), AcCragstoneStructures::FamilyFor(0x04240007), EFamily::None);
	TArray<UStaticMesh*> Meshes;
	UMaterialInterface* Paving = nullptr;
	int32 Totals[4] = {0, 0, 0, 0};
	for (const FSoftObjectPath& Path : AcTownDecorationAssets::Paths(AcTownDecorationAssets::ESet::LeaningSanctuaryTower))
	{
		UObject* Asset = Path.TryLoad();
		if (!TestNotNull(*Path.ToString(), Asset)) { return false; }
		if (UStaticMesh* Mesh = Cast<UStaticMesh>(Asset))
		{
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
		else
		{
			Paving = Cast<UMaterialInterface>(Asset);
		}
	}
	if (!TestEqual(TEXT("Six complete mesh parts"), Meshes.Num(), 6) ||
		!TestNotNull(TEXT("Shared paving finish"), Paving)) { return false; }
	TestTrue(TEXT("Close geometry within budget"), Totals[0] > 0 && Totals[0] < 190000);
	TestTrue(TEXT("Far geometry removes ninety percent"), Totals[3] > 0 && Totals[3] < Totals[0] / 10);
	for (int32 Level = 1; Level < 4; ++Level)
	{
		TestTrue(TEXT("Detail decreases with distance"), Totals[Level] < Totals[Level - 1]);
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
	const TArray<UStaticMeshComponent*> Pieces = AcCragstoneStructures::Attach(*Source, 0x01001777);
	UAcHoltburgPresentationComponent* Presentation = Source->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>();
	if (!TestNotNull(TEXT("Shell presentation owner"), Presentation) ||
		!TestEqual(TEXT("Complete saved shell"), Pieces.Num(), 6)) { return false; }
	Presentation->Present(true);
	TestFalse(TEXT("Remastered hides native shell"), Source->IsVisible());
	for (const UStaticMeshComponent* Piece : Pieces)
	{
		TestTrue(TEXT("Native pivot and rotation retained"), Piece->GetComponentTransform().Equals(Source->GetComponentTransform()));
		TestTrue(TEXT("Saved piece visible"), Piece->IsVisible());
		TestEqual(TEXT("Visual does not block pawn"), Piece->GetCollisionResponseToChannel(ECC_Pawn), ECR_Ignore);
	}
	Presentation->Present(false);
	TestTrue(TEXT("Classic restores native shell"), Source->IsVisible() && Source->GetStaticMesh() == Native);
	for (const UStaticMeshComponent* Piece : Pieces)
	{
		TestFalse(TEXT("Classic hides saved shell"), Piece->IsVisible());
	}
	TArray<uint32> Surfaces = {0x08000233, 0x08000426, 0x08000671, 0x08000427,
		0x080006B0, 0x080006FD, 0x080006B1, 0x080006B2, 0x080006B3, 0x080006B0};
	UStaticMeshComponent* Room = MakeSource();
	UMaterialInterface* Original = Room->GetMaterial(0);
	TestTrue(TEXT("Paving needs no duplicate cell"), AcCragstoneStructures::Attach(*Room, 0x04240005, &Surfaces).IsEmpty());
	UAcHoltburgPresentationComponent* FloorPresentation = Room->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>();
	if (!TestNotNull(TEXT("Paving presentation owner"), FloorPresentation)) { return false; }
	FloorPresentation->Present(true);
	TestTrue(TEXT("Native floor stays visible for camera containment"), Room->IsVisible() && !Room->bHiddenInGame);
	TestTrue(TEXT("Paving changes only the material"), Room->GetMaterial(0) == Paving && Room->GetStaticMesh() == Native &&
		Room->GetCollisionEnabled() == ECollisionEnabled::QueryOnly && Room->GetCollisionResponseToChannel(ECC_Pawn) == ECR_Block);
	FloorPresentation->Present(false);
	TestTrue(TEXT("Classic restores floor finish"), Room->IsVisible() && Room->GetMaterial(0) == Original);
	Surfaces[2] = 0x08000001;
	UStaticMeshComponent* OtherFinish = MakeSource();
	AcCragstoneStructures::Attach(*OtherFinish, 0x04240005, &Surfaces);
	TestTrue(TEXT("Different actual palette stays native"), OtherFinish->GetMaterial(0) == Original &&
		!OtherFinish->ComponentHasTag(TEXT("CragstoneAuthoredBound")));
	UStaticMesh* Incomplete = Meshes.Last();
	UMaterialInterface* Finish = Incomplete->GetMaterial(0);
	const bool bWasDirty = Incomplete->GetOutermost()->IsDirty();
	ON_SCOPE_EXIT { SetSavedMeshSlot(*Incomplete, 0, Finish); Incomplete->GetOutermost()->SetDirtyFlag(bWasDirty); };
	SetSavedMeshSlot(*Incomplete, 0, nullptr);
	UStaticMeshComponent* Fallback = MakeSource();
	TestTrue(TEXT("Incomplete bundle keeps native shell"), AcCragstoneStructures::Attach(*Fallback, 0x01001777).IsEmpty() &&
		Fallback->IsVisible() && Fallback->GetMaterial(0) == Original);
	return true;
}

#endif
