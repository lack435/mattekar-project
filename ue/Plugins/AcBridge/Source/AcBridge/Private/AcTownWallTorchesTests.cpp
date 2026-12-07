#include "AcTownWallTorches.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcCameraBodyTestHelpers.h"
#include "AcFireComponent.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcPrefabLightSlots.h"
#include "AcTownDecorationAssets.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/AssetManager.h"
#include "Engine/StaticMesh.h"
#include "Engine/StreamableManager.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTownWallTorchesTest,
	"Mattekar.Rendering.TownWallTorches", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTownWallTorchesTest::RunTest(const FString& Parameters)
{
	TestFalse(TEXT("An unrelated room receives no torch"), AcTownWallTorches::Supports(0x034F0005));
	const TSharedPtr<FStreamableHandle> Load = UAssetManager::GetStreamableManager().RequestAsyncLoad(
		AcTownDecorationAssets::Paths(AcTownDecorationAssets::ESet::WallTorch));
	if (!TestTrue(TEXT("Torch assets requested"), Load.IsValid())) { return false; }
	Load->WaitUntilComplete(10.f);
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("Preview world"), World)) { return false; }
	const uint32 Shapes[] = {0x04C70005, 0x033D0009, 0x034E0003, 0x034F0004, 0x04C60005};
	const FVector Mounts[] = {FVector(380, 285.1, -190), FVector(-136, .1, -190),
		FVector(499.9, -162.5, 185), FVector(201.5, 1050.1, 180), FVector(-210, -397.5, -240)};
	const double Yaws[] = {180, 180, -90, 180, 0};
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(Shapes); ++Index)
	{
		TestTrue(TEXT("Room prepares shared kit outside Holtburg"),
			AcTownDecorationAssets::RequiredSets(0x3DC7, Shapes[Index]).Contains(AcTownDecorationAssets::ESet::WallTorch));
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
		Actor->SetRootComponent(Source);
		Source->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
		Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Source->SetWorldTransform(FTransform(FRotator(0, 67, 0), FVector(4300, -18000, 1200), FVector(1.2)));
		Source->RegisterComponent();
		const FTransform Original = Source->GetComponentTransform();
		const FTransform Mount(FRotator(0, Yaws[Index], 0), Mounts[Index]);
		AcTownWallTorches::Attach(*Source, Shapes[Index]);
		AcTownWallTorches::Attach(*Source, Shapes[Index]);
		TInlineComponentArray<UStaticMeshComponent*> Parts(Actor);
		TInlineComponentArray<UPointLightComponent*> Lights(Actor);
		// A room the prefab light slots own (#2927) gets its torch from them, per copy, never from here.
		if (FAcPrefabLightTable::Shipped().FindRoom(Shapes[Index]))
		{
			TestEqual(TEXT("A slot-owned room gets no legacy torch mesh"), Parts.Num(), 1);
			TestEqual(TEXT("A slot-owned room gets no legacy torch light"), Lights.Num(), 0);
			continue;
		}
		TestEqual(TEXT("Exactly four shared mesh parts"), Parts.Num(), 5);
		TestEqual(TEXT("Exactly one room light"), Lights.Num(), 1);
		TestEqual(TEXT("Source collision remains authoritative"), Source->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
		TestTrue(TEXT("Source placement unchanged"), Source->GetComponentTransform().Equals(Original));
		for (UStaticMeshComponent* Part : Parts)
		{
			if (Part == Source) { continue; }
			TestTrue(TEXT("Torch follows the prefab mount"), Part->GetRelativeTransform().Equals(Mount));
			TestEqual(TEXT("Torch geometry has no collision"), Part->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
			TestTrue(TEXT("Torch adds no distance field or Lumen cards (#4135)"),
				!Part->bAffectDistanceFieldLighting && !Part->bAffectDynamicIndirectLighting);
		}
		if (Lights.Num() == 1)
		{
			TestTrue(TEXT("Light follows the rotated flame position"), Lights[0]->GetComponentLocation().Equals(
				Original.TransformPosition(Mount.TransformPosition(FVector(0, 28, 58))), .01));
		}
		UAcHoltburgPresentationComponent* Owner = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>();
		if (TestNotNull(TEXT("Presentation owner"), Owner))
		{
			Source->SetCustomPrimitiveDataFloat(1, .17f);
			Owner->UpdateAdditions(true);
			for (UStaticMeshComponent* Part : Parts)
			{
				if (Part != Source) { TestTrue(TEXT("Mesh inherits cell ambient"), Part->GetCustomPrimitiveData().Data == Source->GetCustomPrimitiveData().Data); }
			}
			Owner->Present(true);
			ExpectCameraBodies(*this, *Actor);
			Owner->UpdateAdditions(false);
			for (UPointLightComponent* Light : Lights) { TestFalse(TEXT("Hidden room extinguishes torch"), Light->IsVisible()); }
			Owner->DestroyComponent();
			for (UPointLightComponent* Light : Lights) { TestFalse(TEXT("Unload retires light"), Light->IsRegistered()); }
			for (UStaticMeshComponent* Part : Parts)
			{
				if (Part != Source) { TestFalse(TEXT("Unload retires mesh"), Part->IsRegistered()); }
			}
		}
	}
	World->DestroyWorld(false);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTownWallTorchRemoveTest,
	"Mattekar.Rendering.TownWallTorchRemoval", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTownWallTorchRemoveTest::RunTest(const FString& Parameters)
{
	// A slot table edit takes one torch off a room (#2928); another torch on the same shell stays.
	const TSharedPtr<FStreamableHandle> Load = UAssetManager::GetStreamableManager().RequestAsyncLoad(
		AcTownDecorationAssets::Paths(AcTownDecorationAssets::ESet::WallTorch));
	if (!TestTrue(TEXT("Torch assets requested"), Load.IsValid())) { return false; }
	Load->WaitUntilComplete(10.f);
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("Preview world"), World)) { return false; }
	AActor* Actor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Source);
	Source->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
	Source->RegisterComponent();
	const FTransform Removed(FRotator(0, -90, 0), FVector(499.9, -162.5, 185));
	const FTransform Kept(FRotator(0, 180, 0), FVector(-136, .1, -190));
	UAcHoltburgPresentationComponent::AddWallTorch(*Source, Removed);
	UAcHoltburgPresentationComponent::AddWallTorch(*Source, Kept);
	UAcHoltburgPresentationComponent::RemoveWallTorch(*Source, Removed);
	TInlineComponentArray<UStaticMeshComponent*> Parts(Actor);
	TInlineComponentArray<UPointLightComponent*> Lights(Actor);
	TInlineComponentArray<UAcFireComponent*> Fires(Actor);
	// The kit's fire draws its own pieces; they are counted as its fire, not as torch parts.
	Parts.RemoveAll([](const UStaticMeshComponent* Part)
		{ return !Part->IsRegistered() || Part->ComponentHasTag(TEXT("MattekarFireKit")); });
	Lights.RemoveAll([](const UPointLightComponent* Light) { return !Light->IsRegistered(); });
	Fires.RemoveAll([](const UAcFireComponent* Fire) { return !Fire->IsRegistered(); });
	TestEqual(TEXT("The source and the kept torch's four parts remain"), Parts.Num(), 5);
	TestEqual(TEXT("Only the kept torch's fire remains"), Fires.Num(), 1);
	if (Fires.Num() == 1)
	{
		const USceneComponent* Flame = Fires[0]->GetAttachParent();
		TestTrue(TEXT("The kept fire burns on the kept torch"), Flame && Flame->GetRelativeTransform().Equals(Kept));
	}
	TestEqual(TEXT("Only the kept torch's light remains"), Lights.Num(), 1);
	for (UStaticMeshComponent* Part : Parts)
	{
		if (Part != Source) { TestTrue(TEXT("What remains is the kept torch"), Part->GetRelativeTransform().Equals(Kept)); }
	}
	if (Lights.Num() == 1)
	{
		TestTrue(TEXT("The kept light is the kept torch's flame"),
			Lights[0]->GetRelativeLocation().Equals(Kept.TransformPosition(FVector(0, 28, 58)), .01));
	}
	World->DestroyWorld(false);
	return !HasAnyErrors();
}
#endif
