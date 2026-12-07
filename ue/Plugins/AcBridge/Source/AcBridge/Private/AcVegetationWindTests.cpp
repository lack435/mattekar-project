#include "AcVegetationWindDomain.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcVegetationWindShelterTest, "Mattekar.Biome.VegetationWind.ShelteredWorldArt",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcVegetationWindShelterTest::RunTest(const FString&)
{
	// #3679: the flowering plant in a Sho Arcanum vase is retail setup 0x020007A2, drawn as this bush.
	UStaticMesh* Bush = LoadObject<UStaticMesh>(nullptr, TEXT(
		"/Game/Mattekar/Rendition/WorldArt/TemperateCorner/temperate-low-bush/StaticMeshes/temperate-low-bush.temperate-low-bush"));
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("World-art bush"), Bush) || !TestNotNull(TEXT("Engine cube"), Cube))
	{
		return false;
	}
	UAcVegetationWindDomain* Wind = NewObject<UAcVegetationWindDomain>(GetTransientPackage());
	const auto Place = [](UStaticMesh* Mesh)
	{
		UStaticMeshComponent* Component = NewObject<UStaticMeshComponent>(GetTransientPackage());
		Component->SetStaticMesh(Mesh);
		return Component;
	};

	UStaticMeshComponent* Indoor = Place(Bush);
	Wind->AddWorldArt(*Indoor, true);
	TestFalse(TEXT("A sheltered copy does not sway"), Indoor->bEvaluateWorldPositionOffset);

	UStaticMeshComponent* Outdoor = Place(Bush);
	Wind->AddWorldArt(*Outdoor, false);
	TestTrue(TEXT("An exposed copy keeps its sway"), Outdoor->bEvaluateWorldPositionOffset);

	UStaticMeshComponent* Enclosed = Place(Bush);
	Wind->AddWorldArt(*Enclosed, true);
	Wind->AddEnclosedWorldArt(*Enclosed);
	TestTrue(TEXT("A copy in an enclosed cell sways in the dungeon breeze"), Enclosed->bEvaluateWorldPositionOffset);
	TestTrue(TEXT("Its small sway keeps its shadow cached"),
		Enclosed->ShadowCacheInvalidationBehavior == EShadowCacheInvalidationBehavior::Rigid);

	UStaticMeshComponent* EnclosedOther = Place(Cube);
	Wind->AddEnclosedWorldArt(*EnclosedOther);
	TestTrue(TEXT("The breeze leaves meshes that are not world art alone"),
		EnclosedOther->ShadowCacheInvalidationBehavior != EShadowCacheInvalidationBehavior::Rigid);

	UStaticMeshComponent* Other = Place(Cube);
	Wind->AddWorldArt(*Other, true);
	TestTrue(TEXT("Shelter leaves meshes that are not world art alone"), Other->bEvaluateWorldPositionOffset);
	return true;
}
#endif
