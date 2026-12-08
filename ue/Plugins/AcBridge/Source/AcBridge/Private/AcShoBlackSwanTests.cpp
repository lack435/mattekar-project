#include "AcShoBlackSwan.h"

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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcShoBlackSwanTest, "Mattekar.Rendering.ShoBlackSwan.SavedBundleAndRestoration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcShoBlackSwanTest::RunTest(const FString& Parameters)
{
	TestTrue(TEXT("Exterior loads in every town"), AcTownDecorationAssets::RequiredSets(0xFFFF,
		AcShoBlackSwan::ExteriorId).Contains(AcTownDecorationAssets::ESet::ShoBlackSwan));
	TestTrue(TEXT("Room loads without an exterior"), AcTownDecorationAssets::RequiredSets(0xFFFF,
		0x03660002).Contains(AcTownDecorationAssets::ESet::ShoBlackSwanInterior));
	TestTrue(TEXT("Stair loads independently"), AcTownDecorationAssets::RequiredSets(0xFFFF,
		AcShoBlackSwan::StairId).Contains(AcTownDecorationAssets::ESet::ShoBlackSwanInterior));
	TestTrue(TEXT("Stair uses authored prop lifecycle"),
		AcAuthoredProp::Role(AcShoBlackSwan::StairId) == AcAuthoredProp::ERole::ShoBlackSwanStair);
	TestFalse(TEXT("Neighboring room remains native"), AcShoBlackSwan::IsRoom(0x03660008));
	TArray<FSoftObjectPath> Paths = AcShoBlackSwan::AssetPaths();
	Paths.Append(AcShoBlackSwan::InteriorAssetPaths());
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
	for (uint32 Identity : {AcShoBlackSwan::ExteriorId, uint32(0x03660002)})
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
		const FString Name = Identity == AcShoBlackSwan::ExteriorId ? TEXT("SM_roof") : TEXT("SM_room_03660002");
		UStaticMesh* Saved = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(AcShoBlackSwan::AssetRoot) + Name);
		UMaterialInterface* Finish = Saved->GetMaterial(0);
		const auto Attach = [&]()
		{
			AcShoBlackSwan::AttachExterior(*Source, Identity);
			AcShoBlackSwan::AttachRoom(*Source, Identity);
		};
		SetSavedMeshSlot(*Saved, 0, nullptr);
		Attach();
		TestNull(TEXT("Incomplete material bundle leaves native visible"), Actor->FindComponentByClass<UAcHoltburgPresentationComponent>());
		SetSavedMeshSlot(*Saved, 0, Finish);
		Attach();
		Attach();
		UAcHoltburgPresentationComponent* Owner = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>();
		if (!TestNotNull(TEXT("Saved attachment created"), Owner))
		{
			return false;
		}
		TestEqual(TEXT("Duplicate bind adds once"), Owner->Additions.Num(), Identity == AcShoBlackSwan::ExteriorId ? 2 : 1);
		Owner->Present(true);
		TestTrue(TEXT("Rotated scaled native placement retained"), Owner->Additions[0]->GetComponentTransform().Equals(Pose));
		TestTrue(TEXT("Native paint hidden"), Source->GetMaterial(0) != Original);
		TestEqual(TEXT("Authored visual ignores gameplay pawn"), Owner->Additions[0]->GetCollisionResponseToChannel(ECC_Pawn), ECR_Ignore);
		ExpectCameraBodies(*this, *Actor, Source);
		Owner->Present(false);
		TestTrue(TEXT("Classic restores original paint"), Source->GetMaterial(0) == Original);
		TestFalse(TEXT("Classic hides authored attachment"), Owner->Additions[0]->IsVisible());
		TestTrue(TEXT("Native mesh retained"), Source->GetStaticMesh() == Native);
		TestEqual(TEXT("Native collision retained"), Source->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
	}
	return !HasAnyErrors();
}
#endif
