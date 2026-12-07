#include "AcVolcanicGeyser.h"
#include "AcWorldStreamerHelpers.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"

namespace AcVolcanicGeyser
{
	bool IsEligible(uint32 LandblockWord, uint32 SetupId, uint8 WorldArtRendition)
	{
		return WorldArtRendition == 2 && SetupId == 0x020003CB &&
			AcWorldStreamerPrivate::IsVolcanicStudyLandblock(LandblockWord);
	}

	void Configure(UStaticMeshComponent& Component, uint32 LandblockWord,
		uint32 SetupId, uint8 WorldArtRendition)
	{
		if (!IsEligible(LandblockWord, SetupId, WorldArtRendition)) { return; }
		// Reuse the promoted fracture kit with a procedural mineral surface. Load both
		// before replacing anything so an unavailable asset retains the source mound.
		UStaticMesh* Crown = LoadObject<UStaticMesh>(nullptr,
			TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_VolcanicFractureCrown"));
		UMaterialInterface* Surface = LoadObject<UMaterialInterface>(nullptr,
			TEXT("/Game/Mattekar/RuntimeContent/M_AcGeyserMineralSurface"));
		if (!Crown || !Surface || !Component.SetStaticMesh(Crown)) { return; }
		for (int32 Slot = 0; Slot < Component.GetNumMaterials(); ++Slot)
		{
			Component.SetMaterial(Slot, Surface);
		}
	}

	void FitInstances(const UStaticMeshComponent& Component, TArray<FTransform>& Transforms)
	{
		const UStaticMesh* Mesh = Component.GetStaticMesh();
		if (!Mesh || Mesh->GetFName() != TEXT("SM_VolcanicFractureCrown")) { return; }
		for (FTransform& Transform : Transforms)
		{
			// A roughly three-metre broken rim, buried at its skirt. Work on visual
			// copies only: setup scripts still originate at the untouched placement.
			Transform.AddToTranslation(Transform.TransformVector(FVector(0, 0, -8)));
			Transform.MultiplyScale3D(FVector(0.85, 0.85, 1.8));
		}
	}
}

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcVolcanicGeyserScopeTest,
	"Mattekar.WorldArt.VolcanicGeyserScope",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcVolcanicGeyserScopeTest::RunTest(const FString&)
{
	TestTrue(TEXT("Remastered study geyser"), AcVolcanicGeyser::IsEligible(0xB9EE, 0x020003CB, 2));
	TestFalse(TEXT("Classic"), AcVolcanicGeyser::IsEligible(0xB9EE, 0x020003CB, 0));
	TestFalse(TEXT("Restored"), AcVolcanicGeyser::IsEligible(0xB9EE, 0x020003CB, 1));
	TestFalse(TEXT("Other scenery"), AcVolcanicGeyser::IsEligible(0xB9EE, 0x02000847, 2));
	TestFalse(TEXT("Outside island"), AcVolcanicGeyser::IsEligible(0xB2EE, 0x020003CB, 2));
	return true;
}
#endif
