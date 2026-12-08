#include "AcShoTower.h"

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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcShoTowerTest, "Mattekar.Rendering.ShoTower.SavedBundleAndRestoration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcShoTowerTest::RunTest(const FString& Parameters)
{
	TestTrue(TEXT("Exterior loads outside the reviewed town"), AcTownDecorationAssets::RequiredSets(0xFFFF,
		AcShoTower::ExteriorId).Contains(AcTownDecorationAssets::ESet::ShoTower));
	TestTrue(TEXT("Room loads independently"), AcTownDecorationAssets::RequiredSets(0xFFFF,
		0x03630002).Contains(AcTownDecorationAssets::ESet::ShoTowerInterior));
	for (uint32 Identity : {AcShoTower::InnerStairId, AcShoTower::EntryStairId})
	{
		TestTrue(TEXT("Each stair loads independently"), AcTownDecorationAssets::RequiredSets(0xFFFF,
			Identity).Contains(AcTownDecorationAssets::ESet::ShoTowerInterior));
	}
	TestTrue(TEXT("Inner stair has its own mesh route"), AcAuthoredProp::Role(AcShoTower::InnerStairId) == AcAuthoredProp::ERole::ShoTowerInnerStair);
	TestTrue(TEXT("Entry stair has its own mesh route"), AcAuthoredProp::Role(AcShoTower::EntryStairId) == AcAuthoredProp::ERole::ShoTowerEntryStair);
	TestFalse(TEXT("Neighboring shape stays native"), AcShoTower::IsRoom(0x0363000F));
	TestTrue(TEXT("Second pagoda shares the saved exterior"), AcTownDecorationAssets::RequiredSets(0xFFFF,
		0x01002E64).Contains(AcTownDecorationAssets::ESet::ShoTower));
	TestTrue(TEXT("Second pagoda rooms load their own bundle"), AcTownDecorationAssets::RequiredSets(0xFFFF,
		0x0562000A).Contains(AcTownDecorationAssets::ESet::ShoPagodaInterior));
	TestFalse(TEXT("Shape beyond the second pagoda stays native"), AcShoTower::IsRoom(0x05620015));
	TArray<FSoftObjectPath> Paths = AcShoTower::AssetPaths();
	Paths.Append(AcShoTower::InteriorAssetPaths());
	Paths.Append(AcShoTower::PagodaInteriorAssetPaths());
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
	for (uint32 Identity : {AcShoTower::ExteriorId, AcShoTower::PagodaExteriorId, uint32(0x03630002),
		uint32(0x0562000A), uint32(0x05620005), uint32(0x05620007)})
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
		const bool bExterior = AcShoTower::IsExterior(Identity);
		const FString Path = Identity == 0x0562000A ? FString(AcShoTower::PagodaAssetRoot) + TEXT("SM_room_0562000A") :
			FString(AcShoTower::AssetRoot) + (bExterior ? TEXT("SM_roof_upper") : Identity == 0x05620005 ?
			TEXT("SM_room_03630008") : Identity == 0x05620007 ? TEXT("SM_room_0363000A") : TEXT("SM_room_03630002"));
		UStaticMesh* Saved = AcTownDecorationAssets::Resolve<UStaticMesh>(Path);
		if (!TestNotNull(TEXT("Expected saved room or roof loaded"), Saved))
		{
			return false;
		}
		UMaterialInterface* Finish = Saved->GetMaterial(0);
		const auto Attach = [&]()
		{
			AcShoTower::AttachExterior(*Source, Identity);
			AcShoTower::AttachRoom(*Source, Identity, Pose);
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
		TestEqual(TEXT("Duplicate bind adds once"), Owner->Additions.Num(), bExterior ? 3 : 1);
		TestTrue(TEXT("Correct saved mesh assigned to this native owner"), Owner->Additions.ContainsByPredicate(
			[Saved](const UStaticMeshComponent* Detail) { return Detail->GetStaticMesh() == Saved; }));
		Owner->Present(true);
		TestTrue(TEXT("Rotated scaled placement retained"), Owner->Additions[0]->GetComponentTransform().Equals(Pose));
		if (AcShoTower::IsPagodaRoom(Identity))
		{
			FTransform Nudged = Pose;
			Nudged.AddToTranslation(FVector(.43, -.21, .16));
			Nudged.SetScale3D(Pose.GetScale3D() * .999);
			Source->SetWorldTransform(Nudged);
			AcShoTower::ReposePagodaRoom(*Source, Pose);
			TestTrue(TEXT("Depth tuning preserves the second pagoda join frame"),
				Owner->Additions[0]->GetComponentTransform().Equals(Pose));
		}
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
