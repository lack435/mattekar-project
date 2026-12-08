#include "AcShoGrocer.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "AcAuthoredPropPolicy.h"
#include "AcCameraBodyTestHelpers.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "AcSavedMeshSlotTestHelpers.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcShoGrocerTest, "Mattekar.Rendering.ShoGrocer.SavedBundleAndRestoration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcShoGrocerTest::RunTest(const FString& Parameters)
{
	TestTrue(TEXT("Exterior loads outside the reviewed town"), AcTownDecorationAssets::RequiredSets(0xFFFF,
		AcShoGrocer::ExteriorId).Contains(AcTownDecorationAssets::ESet::ShoGrocer));
	TestTrue(TEXT("Room loads independently"), AcTownDecorationAssets::RequiredSets(0xFFFF,
		0x03840002).Contains(AcTownDecorationAssets::ESet::ShoGrocerInterior));
	TestTrue(TEXT("Stair loads independently"), AcTownDecorationAssets::RequiredSets(0xFFFF,
		AcShoGrocer::StairId).Contains(AcTownDecorationAssets::ESet::ShoGrocerInterior));
	TestTrue(TEXT("Stair uses the grocer mesh"), AcAuthoredProp::Role(AcShoGrocer::StairId) == AcAuthoredProp::ERole::ShoGrocerStair);
	TestFalse(TEXT("Neighboring shape stays native"), AcShoGrocer::IsRoom(0x03840009));
	TestFalse(TEXT("Neighboring exterior stays native"), AcTownDecorationAssets::RequiredSets(0xFFFF,
		0x01000DDB).Contains(AcTownDecorationAssets::ESet::ShoGrocer));
	TArray<FSoftObjectPath> Paths = AcShoGrocer::AssetPaths();
	Paths.Append(AcShoGrocer::InteriorAssetPaths());
	Paths.Append(AcShoGrocer::AssetPaths(true));
	Paths.Append(AcShoGrocer::InteriorAssetPaths(true));
	for (uint32 Block : {0x17B2u, 0x21B0u, 0x2B11u})
	{
		TestTrue(TEXT("Shingled exterior streams at each placement"), AcTownDecorationAssets::RequiredSets(Block,
			AcShoGrocer::ShingledExteriorId).Contains(AcTownDecorationAssets::ESet::ShoShingledGrocer));
		for (uint32 Shape = 0x04D30000; Shape <= 0x04D30008; ++Shape)
		{
			TestTrue(TEXT("Shingled room streams independently"), AcTownDecorationAssets::RequiredSets(Block,
				Shape).Contains(AcTownDecorationAssets::ESet::ShoShingledGrocerInterior));
		}
	}
	for (const FSoftObjectPath& Path : Paths)
	{
		UObject* Asset = Path.TryLoad();
		if (!TestNotNull(*Path.ToString(), Asset))
		{
			return false;
		}
		if (const UStaticMesh* Mesh = Cast<UStaticMesh>(Asset))
		{
			TestTrue(TEXT("Three or four saved LODs, a room two or more (#5005)"), Mesh->GetNumLODs() >= (Mesh->GetName().StartsWith(TEXT("SM_room_")) ? 2 : 3) && Mesh->GetNumLODs() <= 4);
		}
	}
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	UStaticMesh* Native = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	for (uint32 Identity : {AcShoGrocer::ExteriorId, uint32(0x03840002), AcShoGrocer::ShingledExteriorId, uint32(0x04D30007)})
	{
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
		Actor->AddInstanceComponent(Source);
		Actor->SetRootComponent(Source);
		Source->SetStaticMesh(Native);
		Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Source->RegisterComponent();
		const FTransform Pose(FRotator(0, 37, 0), FVector(7100, -6500, 1500), FVector(1.2));
		Source->SetWorldTransform(Pose);
		UMaterialInterface* Original = Source->GetMaterial(0);
		const FString Name = AcShoGrocer::IsExterior(Identity) ? TEXT("SM_roof_upper") :
			(AcShoGrocer::IsShingledRoom(Identity) ? TEXT("Shingled/SM_room_04D30007") : TEXT("SM_room_03840002"));
		UStaticMesh* Saved = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(AcShoGrocer::AssetRoot) + Name);
		UMaterialInterface* Finish = Saved->GetMaterial(0);
		const auto Attach = [&]()
		{
			AcShoGrocer::AttachExterior(*Source, Identity);
			AcShoGrocer::AttachRoom(*Source, Identity);
		};
		SetSavedMeshSlot(*Saved, 0, nullptr);
		Attach();
		TestNull(TEXT("Incomplete bundle leaves native visible"), Actor->FindComponentByClass<UAcHoltburgPresentationComponent>());
		SetSavedMeshSlot(*Saved, 0, Finish);
		Attach();
		Attach();
		UAcHoltburgPresentationComponent* Owner = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>();
		if (!TestNotNull(TEXT("Saved attachment created"), Owner))
		{
			return false;
		}
		TestEqual(TEXT("Duplicate bind adds once"), Owner->Additions.Num(), AcShoGrocer::IsExterior(Identity) ? 3 : 1);
		Owner->Present(true);
		TestTrue(TEXT("Rotated scaled placement retained"), Owner->Additions[0]->GetComponentTransform().Equals(Pose));
		TestTrue(TEXT("Native paint hidden"), Source->GetMaterial(0) != Original);
		TestEqual(TEXT("Gameplay pawn ignored"), Owner->Additions[0]->GetCollisionResponseToChannel(ECC_Pawn), ECR_Ignore);
		ExpectCameraBodies(*this, *Actor, Source);
		Owner->Present(false);
		TestTrue(TEXT("Classic restores original paint"), Source->GetMaterial(0) == Original);
		TestFalse(TEXT("Classic hides authored additions"), Owner->Additions[0]->IsVisible());
		TestTrue(TEXT("Native mesh retained"), Source->GetStaticMesh() == Native);
		TestEqual(TEXT("Native collision retained"), Source->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
	}
	return !HasAnyErrors();
}
#endif
