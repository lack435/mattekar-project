#include "AcAuthoredPropComponent.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcAuthoredPropCatalog.h"
#include "AcAuthoredPropPolicy.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/TextureLightProfile.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGharundimHangingLanternTest,
	"Mattekar.Rendering.AuthoredProps.GharundimHangingLantern",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGharundimHangingLanternTest::RunTest(const FString& Parameters)
{
	TestTrue(TEXT("Exact hanging identity routes"),
		AcAuthoredProp::Role(0x0200032E) == AcAuthoredProp::ERole::GharundimHangingLantern);
	UStaticMesh* Saved = LoadObject<UStaticMesh>(nullptr,
		TEXT("/Game/Mattekar/Rendition/WorldArt/Gharundim/HangingLantern/SM_HangingLantern.SM_HangingLantern"));
	if (!TestNotNull(TEXT("Saved replacement resolves"), Saved)) { return false; }
	TestEqual(TEXT("Four distance LODs"), Saved->GetNumLODs(), 4);
	for (const FStaticMaterial& Material : Saved->GetStaticMaterials())
	{
		TestNotNull(TEXT("Saved finish resolves"), Material.MaterialInterface.Get());
	}
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	AActor* Actor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Source);
	Source->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
	Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	Source->RegisterComponent();
	UAcAuthoredPropComponent::Attach(*Source, 0x0200032E);
	UAcAuthoredPropComponent* Overlay = Actor->FindComponentByClass<UAcAuthoredPropComponent>();
	if (!TestNotNull(TEXT("Fixture overlay exists"), Overlay)) { return false; }
	for (const AcAuthoredProp::ERole Lamp : {AcAuthoredProp::ERole::GharundimHangingLantern, AcAuthoredProp::ERole::GharundimLamp})
	{
		TestNotNull(TEXT("Saved light profile resolves"),
			LoadObject<UTextureLightProfile>(nullptr, *AcAuthoredPropCatalog::LightProfilePath(Lamp)));
	}
	Overlay->UpdateHangingLantern(true);
	Overlay->UpdateHangingLantern(true);
	if (!TestEqual(TEXT("Repeated updates own one light"), Overlay->Lights.Num(), 1)) { return false; }
	UPointLightComponent* Light = Overlay->Lights[0];
	TestTrue(TEXT("Shared lighting service illuminates the fixture"), Light->IsVisible() && Light->Intensity > 0.f);
	TestTrue(TEXT("Light sits inside the glass"), Light->GetRelativeLocation().Equals(FVector(0, 0, 20)));
	TestTrue(TEXT("Warm light respects room occlusion"), Light->CastShadows && Light->GetLightColor().R > Light->GetLightColor().B);
	Overlay->Restore();
	TestFalse(TEXT("Restoration extinguishes authored light"), Light->IsVisible());
	Overlay->UpdateHangingLantern(true);
	TestTrue(TEXT("Resume reuses the same light"), Overlay->Lights[0] == Light && Light->IsVisible());
	TestEqual(TEXT("Native gameplay collision retained"), Source->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
	Overlay->ClearParts();
	TestTrue(TEXT("Cleanup releases its light"), Overlay->Lights.IsEmpty() && !Light->IsRegistered());
	Overlay->DestroyComponent();
	return true;
}
#endif
