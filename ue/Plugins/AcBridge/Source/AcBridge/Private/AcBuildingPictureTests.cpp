#include "AcBuildingPictureComponent.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcHoltburgPresentationComponent.h"
#include "AcWinterRoofSnow.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBuildingPictureTest,
	"Mattekar.Rendering.BuildingPicture.HangsOverItsWall",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

static UStaticMeshComponent* SpawnPictureBuilding(UWorld& World, TConstArrayView<FName> Slots)
{
	AActor* Actor = World.SpawnActor<AActor>();
	UStaticMeshComponent* Building = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Building);
	UStaticMesh* Shell = NewObject<UStaticMesh>(Building);
	for (const FName Slot : Slots)
	{
		Shell->GetStaticMaterials().Add(FStaticMaterial(
			UMaterialInstanceDynamic::Create(UMaterial::GetDefaultMaterial(MD_Surface), Shell), Slot));
	}
	Building->SetStaticMesh(Shell);
	Building->RegisterComponent();
	return Building;
}

bool FAcBuildingPictureTest::RunTest(const FString& Parameters)
{
	const FSoftObjectPath Cloth(
		TEXT("/Game/Mattekar/Rendition/WorldArt/Coverings/scarlet-panel/StaticMeshes/scarlet-panel.scarlet-panel"));
	if (!TestNotNull(TEXT("the scarlet hanging loads"), Cloth.TryLoad()))
	{
		return false;
	}
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	const FName PictureSlot(TEXT("surface_0x0800021F"));
	const FName WallSlot(TEXT("surface_0x080008FD"));

	UStaticMeshComponent* Building = SpawnPictureBuilding(*World, {PictureSlot, WallSlot});
	UMaterialInterface* Painted = Building->GetMaterial(0);
	UMaterialInterface* Wall = Building->GetMaterial(1);
	UAcBuildingPictureComponent::Attach(*Building, 0x010025E0);
	UAcBuildingPictureComponent* Pending = Building->GetOwner()->FindComponentByClass<UAcBuildingPictureComponent>();
	if (TestNotNull(TEXT("the listed building waits for its hanging"), Pending) &&
		TestTrue(TEXT("the hanging goes up"), Pending->Hang()))
	{
		UAcHoltburgPresentationComponent* Owner = Building->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>();
		Owner->Present(true);
		TestTrue(TEXT("the painted wall takes its neighbour's finish"), Building->GetMaterial(0) == Wall);
		int32 Drawn = 0;
		for (UStaticMeshComponent* Part : TInlineComponentArray<UStaticMeshComponent*>(Building->GetOwner()))
		{
			if (Part != Building && Part->IsVisible() && Part->GetStaticMesh() == Cloth.ResolveObject())
			{
				++Drawn;
				TestTrue(TEXT("the hanging is lit like the wall it was painted on"),
					Part->LightingChannels.bChannel0 && !Part->LightingChannels.bChannel1 && !Part->LightingChannels.bChannel2);
			}
		}
		TestEqual(TEXT("one hanging is drawn"), Drawn, 1);
		Owner->Present(false);
		TestTrue(TEXT("Classic restores the painted wall"), Building->GetMaterial(0) == Painted);
	}

	// The smithy's sign asks winter's roof snow to leave it bare. The building under it does not.
	const FSoftObjectPath Sign(
		TEXT("/Game/Mattekar/Rendition/WorldArt/SmithySigns/smithy-front-sign/StaticMeshes/smithy-front-sign.smithy-front-sign"));
	UStaticMeshComponent* Smithy =
		SpawnPictureBuilding(*World, {TEXT("surface_0x0800036A"), TEXT("surface_0x080007B6")});
	UAcBuildingPictureComponent::Attach(*Smithy, 0x01002F25);
	Pending = Smithy->GetOwner()->FindComponentByClass<UAcBuildingPictureComponent>();
	if (TestNotNull(TEXT("the smithy sign loads"), Sign.TryLoad()) &&
		TestTrue(TEXT("the smithy sign goes up"), Pending && Pending->Hang()))
	{
		for (UStaticMeshComponent* Part : TInlineComponentArray<UStaticMeshComponent*>(Smithy->GetOwner()))
		{
			TestEqual(TEXT("only the sign sheds snow"), Part->ComponentHasTag(UAcWinterRoofSnow::ShedsSnowTag),
				Part->GetStaticMesh() == Sign.ResolveObject());
		}
	}

	// Without the wall's own finish there is nothing to put behind the hanging.
	UStaticMeshComponent* Bare = SpawnPictureBuilding(*World, {PictureSlot});
	UAcBuildingPictureComponent::Attach(*Bare, 0x010025E0);
	Pending = Bare->GetOwner()->FindComponentByClass<UAcBuildingPictureComponent>();
	TestTrue(TEXT("a building it cannot fit is left alone"), Pending && !Pending->Hang() &&
		!Bare->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>());

	UStaticMeshComponent* Other = SpawnPictureBuilding(*World, {PictureSlot, WallSlot});
	UAcBuildingPictureComponent::Attach(*Other, 0x010025E2);
	TestNull(TEXT("an unlisted building keeps its painting"),
		Other->GetOwner()->FindComponentByClass<UAcBuildingPictureComponent>());
	World->DestroyWorld(false);
	return !HasAnyErrors();
}
#endif
