#include "AcTowerHouse.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcCameraBodyTestHelpers.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/AssetManager.h"
#include "Engine/StaticMesh.h"
#include "Engine/StreamableManager.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTowerHouseTest,
	"Mattekar.Rendering.TowerHouse", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTowerHouseTest::RunTest(const FString& Parameters)
{
	TestTrue(TEXT("Exterior loads outside Holtburg"), AcTownDecorationAssets::RequiredSets(0x3DC7,
		AcTowerHouse::ExteriorId).Contains(AcTownDecorationAssets::ESet::TowerHouse));
	TestTrue(TEXT("Cellar loads outside Holtburg"), AcTownDecorationAssets::RequiredSets(0x3DC7,
		0x04C70005).Contains(AcTownDecorationAssets::ESet::TowerHouse));
	TestFalse(TEXT("Another shape does not inherit the house"), AcTowerHouse::IsRoom(0x04C70007));
	const TSharedPtr<FStreamableHandle> Prepared = UAssetManager::GetStreamableManager().RequestAsyncLoad(
		AcTownDecorationAssets::Paths(AcTownDecorationAssets::ESet::TowerHouse));
	if (!TestTrue(TEXT("House asset request starts"), Prepared.IsValid())) { return false; }
	Prepared->WaitUntilComplete(10.0f);
	if (!TestTrue(TEXT("House assets prepared"), Prepared->HasLoadCompleted())) { return false; }
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("Preview world"), World)) { return false; }
	UStaticMesh* Original = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	const auto Spawn = [&]()
	{
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
		Actor->SetRootComponent(Source);
		Source->SetStaticMesh(Original);
		Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Source->SetCollisionResponseToChannel(ECC_Camera, ECR_Block);
		Source->RegisterComponent();
		Source->SetWorldTransform(FTransform(FRotator(0, 43, 0), FVector(3000, -17000, 700), FVector(1.2)));
		return Source;
	};
	UStaticMeshComponent* Shell = Spawn();
	TestFalse(TEXT("Another house keeps its own design"), AcTowerHouse::AttachExterior(*Shell, 0x01002231));
	TestTrue(TEXT("House attaches globally"), AcTowerHouse::AttachExterior(*Shell, AcTowerHouse::ExteriorId));
	AcTowerHouse::AttachExterior(*Shell, AcTowerHouse::ExteriorId);
	TInlineComponentArray<UStaticMeshComponent*> Parts(Shell->GetOwner());
	TestEqual(TEXT("Exactly eight finish batches without duplicate attachments"), Parts.Num(), 9);
	for (UStaticMeshComponent* Part : Parts)
	{
		if (Part == Shell) { continue; }
		TestTrue(TEXT("Arbitrary position, rotation and scale retained"), Part->GetComponentTransform().Equals(Shell->GetComponentTransform()));
		TestEqual(TEXT("No added gameplay collision"), Part->GetCollisionResponseToChannel(ECC_Pawn), ECR_Ignore);
		TestEqual(TEXT("Authored silhouette supports camera queries"), Part->GetCollisionResponseToChannel(ECC_Camera), ECR_Block);
	}
	TestTrue(TEXT("Retail mesh retained"), Shell->GetStaticMesh() == Original);
	TestEqual(TEXT("Retail collision retained"), Shell->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
	UAcHoltburgPresentationComponent* Owner = Shell->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>();
	if (TestNotNull(TEXT("Native presentation owner"), Owner))
	{
		Owner->Present(true);
		ExpectCameraBodies(*this, *Shell->GetOwner());
		Shell->SetVisibility(false);
		Shell->SetCastShadow(false);
		Shell->SetAffectIndirectLightingWhileHidden(true);
		Owner->bApplied = true;
		Owner->Restore();
		TestTrue(TEXT("Classic restores source visibility"), Shell->IsVisible());
		TestTrue(TEXT("Classic restores original shadow"), Shell->CastShadow);
		TestFalse(TEXT("Classic restores hidden indirect-lighting flag"), Shell->bAffectIndirectLightingWhileHidden);
		Owner->DestroyComponent();
		for (UStaticMeshComponent* Part : Parts)
		{
			if (Part != Shell) { TestFalse(TEXT("Stream teardown retires additions"), Part->IsRegistered()); }
		}
	}
	UStaticMeshComponent* Room = Spawn();
	UStaticMesh* RoomMesh = NewObject<UStaticMesh>();
	const TArray<uint32> Surfaces = {0x080001A5, 0x08000372, 0x08000723};
	TMap<FName, int32> Slots;
	for (int32 Index = 0; Index < Surfaces.Num(); ++Index)
	{
		const FName Name(*FString::Printf(TEXT("surface_0x%08X"), Surfaces[Index]));
		RoomMesh->GetStaticMaterials().Emplace(Original->GetMaterial(0), Name);
		Slots.Add(Name, Index);
	}
	Room->SetStaticMesh(RoomMesh);
	AcTowerHouse::AttachRoom(*Room, 0x04C70005, Slots, Surfaces);
	Owner = Room->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>();
	if (TestNotNull(TEXT("Cellar materials have a native owner"), Owner) &&
		TestTrue(TEXT("Both cellar stone slots are bound"), Owner->Slots.Contains(0) && Owner->Slots.Contains(1)))
	{
		TestEqual(TEXT("Cellar uses a vertical wall material"), Owner->Materials[Owner->Slots.Find(0)]->GetName(), FString(TEXT("M_BasementWall")));
		TestEqual(TEXT("Floor retains horizontal mapping"), Owner->Materials[Owner->Slots.Find(1)]->GetName(), FString(TEXT("M_StoneFloor")));
		for (int32 Index = 0; Index < Owner->Slots.Num(); ++Index)
		{
			Room->SetMaterial(Owner->Slots[Index], Owner->Materials[Index]);
		}
		Owner->bApplied = true;
		Owner->Restore();
		TestEqual(TEXT("Classic restores the source wall"), Room->GetMaterial(0), Original->GetMaterial(0));
		TestTrue(TEXT("Room geometry is unchanged"), Room->GetStaticMesh() == RoomMesh);
	}
	UStaticMesh* TrimMesh = NewObject<UStaticMesh>();
	const TArray<uint32> TrimSurfaces = {0x08000722, 0x080008DE};
	TMap<FName, int32> TrimSlots;
	for (int32 Index = 0; Index < TrimSurfaces.Num(); ++Index)
	{
		const FName Name(*FString::Printf(TEXT("surface_0x%08X"), TrimSurfaces[Index]));
		TrimMesh->GetStaticMaterials().Emplace(Original->GetMaterial(0), Name);
		TrimSlots.Add(Name, Index);
	}
	UStaticMeshComponent* TowerRoom = Spawn();
	TowerRoom->SetStaticMesh(TrimMesh);
	AcTowerHouse::AttachRoom(*TowerRoom, 0x04C70002, TrimSlots, TrimSurfaces);
	Owner = TowerRoom->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>();
	if (TestNotNull(TEXT("Tower room materials have a native owner"), Owner) &&
		TestTrue(TEXT("Tower trim and ceiling slots are bound"), Owner->Slots.Contains(0) && Owner->Slots.Contains(1)))
	{
		TestEqual(TEXT("Shared upper plaster stays plaster behind authored oak backbands"), Owner->Materials[Owner->Slots.Find(0)]->GetName(), FString(TEXT("M_Plaster")));
		TestEqual(TEXT("Tower ceiling retains plaster"), Owner->Materials[Owner->Slots.Find(1)]->GetName(), FString(TEXT("M_Plaster")));
	}
	if (TestEqual(TEXT("Tower room adds its joinery once"), Owner ? Owner->Additions.Num() : 0, 1))
	{
		// The drawn room stays the Lumen proxy (#4127).
		TestTrue(TEXT("Joinery adds no distance field or Lumen cards"),
			!Owner->Additions[0]->bAffectDistanceFieldLighting && !Owner->Additions[0]->bAffectDynamicIndirectLighting);
	}
	UStaticMeshComponent* WingRoom = Spawn();
	WingRoom->SetStaticMesh(TrimMesh);
	AcTowerHouse::AttachRoom(*WingRoom, 0x04C70003, TrimSlots, TrimSurfaces);
	Owner = WingRoom->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>();
	if (TestNotNull(TEXT("Wing room materials have a native owner"), Owner) &&
		TestTrue(TEXT("Wing wall slot is bound"), Owner->Slots.Contains(0)))
	{
		TestEqual(TEXT("The same surface retains plaster on wing walls"), Owner->Materials[Owner->Slots.Find(0)]->GetName(), FString(TEXT("M_Plaster")));
	}
	World->DestroyWorld(false);
	return !HasAnyErrors();
}
#endif
