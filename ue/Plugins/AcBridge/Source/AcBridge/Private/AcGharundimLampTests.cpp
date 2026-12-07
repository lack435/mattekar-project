#include "AcAuthoredPropComponent.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcAssetLibrary.h"
#include "AcAuthoredPropPolicy.h"
#include "AcGharundimBazaarInterior.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcSetupLightService.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGharundimLampTest,
	"Mattekar.Rendering.AuthoredProps.GharundimLamp",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGharundimLampTest::RunTest(const FString& Parameters)
{
	TestTrue(TEXT("Exact pedestal setup routes globally"),
		AcAuthoredProp::Role(0x02000719) == AcAuthoredProp::ERole::GharundimLamp);
	TestTrue(TEXT("Other lamp identity remains native"),
		AcAuthoredProp::Role(0x02000718) == AcAuthoredProp::ERole::None);
	// This isolated fixture must not initialize the live bridge or require DAT exports.
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	AActor* Actor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Source);
	UStaticMesh* Native = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	Source->SetStaticMesh(Native);
	Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	Source->RegisterComponent();
	Source->SetWorldLocation(FVector(1200, 700, 200));
	// The same setup in the bazaar must no longer gain a second, room-owned shell.
	// Load that owner's optional bundle so an unavailable room cannot hide a duplicate.
	for (const FSoftObjectPath& Path : AcGharundimBazaarInterior::AssetPaths())
	{
		if (!TestNotNull(*Path.ToString(), Path.TryLoad())) { return false; }
	}
	AcGharundimBazaarInterior::AttachProp(*Source, 0x03B10019, 0x02000719,
		{0x0800071D, 0x08000720, 0x08000719, 0x080004BB});
	TestNull(TEXT("Bazaar does not claim this globally routed prop"),
		Actor->FindComponentByClass<UAcHoltburgPresentationComponent>());
	UAcAuthoredPropComponent::Attach(*Source, 0x02000719);
	UAcAuthoredPropComponent::Attach(*Source, 0x02000719);
	TInlineComponentArray<UAcAuthoredPropComponent*> Overlays(Actor);
	if (!TestEqual(TEXT("Single global owner"), Overlays.Num(), 1)) { return false; }
	UAcAuthoredPropComponent* Overlay = Overlays[0];
	Overlay->PrepareAssets();
	FlushAsyncLoading();
	if (!TestTrue(TEXT("Existing shipped lamp loads"), Overlay->LoadParts())) { return false; }
	if (!TestEqual(TEXT("One complete post"), Overlay->Parts.Num(), 1)) { return false; }
	UStaticMeshComponent* Part = Overlay->Parts[0];
	TestEqual(TEXT("Reuses accepted bazaar mesh"), Part->GetStaticMesh()->GetName(), FString(TEXT("SM_LampPost")));
	TestTrue(TEXT("Post stays at native placement"), Part->GetComponentTransform().Equals(Source->GetComponentTransform()));
	TestFalse(TEXT("Glass housing cannot swallow its own light"), Part->CastShadow);
	TestEqual(TEXT("Replacement has no gameplay collision"), Part->GetCollisionEnabled(), ECollisionEnabled::NoCollision);

	UAcAssetLibrary* Assets = NewObject<UAcAssetLibrary>();
	FAcLight NativeLight{};
	NativeLight.AcOffset = FVector(-2, -2, 2);
	NativeLight.Color = FLinearColor(0, .39f, 1);
	NativeLight.Intensity = 100;
	NativeLight.FalloffM = 6;
	Assets->SetupLightDefs.Add(0x02000719, {NativeLight});
	UAcSetupLightService* Service = NewObject<UAcSetupLightService>();
	Service->Initialize(Assets);
	TArray<TWeakObjectPtr<ULightComponent>> Lights;
	Service->AttachSetupLights(Actor, 0x02000719, true, &Lights, true, true);
	if (!TestEqual(TEXT("One native light remains the owner"), Lights.Num(), 1)) { return false; }
	UPointLightComponent* Light = CastChecked<UPointLightComponent>(Lights[0].Get());
	Service->UpdateSpawnedLights();
	const FVector NativeLocation = Light->GetRelativeLocation();
	const FLinearColor NativeColor = Light->GetLightColor();
	const float NativeIntensity = Light->Intensity;
	const float NativeRadius = Light->AttenuationRadius;
	const float NativeSourceRadius = Light->SourceRadius;
	// Exercise the installed presentation's visibility gate without a game-instance UI.
	Overlay->bApplied = true;
	Source->SetVisibility(false);
	Part->SetVisibility(true);
	Service->UpdateSpawnedLights();
	TestTrue(TEXT("Emitter sits inside the glass"), Light->GetRelativeLocation().Equals(FVector(0, 0, 119)));
	TestTrue(TEXT("Cool pool has substantial red and green"), Light->GetLightColor().R > .8f && Light->GetLightColor().G > .88f);
	// A street lamp keeps the outdoor policy; the bazaar's softer pool stays in the bazaar (#3768).
	TestTrue(TEXT("Street lamp keeps the outdoor intensity"), FMath::IsNearlyEqual(Light->Intensity, NativeIntensity));
	TestEqual(TEXT("Street lamp keeps the outdoor pool"), Light->AttenuationRadius, NativeRadius);
	TestEqual(TEXT("Small soft source"), Light->SourceRadius, 6.f);

	// The same lamp inside a building takes the bazaar's tuning.
	{
		// That tuning is relative to the ac.Light* policy, which retail's room lighting replaces on an
		// undrawn interior lamp: the baseline is read under the policy, the drawn lamp under retail's.
		IConsoleVariable* RetailShape = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.RetailLightShape"));
		const int32 OldRetailShape = RetailShape->GetInt();
		const EConsoleVariableFlags OldRetailPriority = static_cast<EConsoleVariableFlags>(RetailShape->GetFlags() & ECVF_SetByMask);
		ON_SCOPE_EXIT
		{
			if (OldRetailPriority == ECVF_SetByConsole) { RetailShape->Set(OldRetailShape, ECVF_SetByConsole); }
			else { RetailShape->Unset(ECVF_SetByConsole); }
		};
		RetailShape->Set(0, ECVF_SetByConsole);
		AActor* RoomActor = World->SpawnActor<AActor>();
		UStaticMeshComponent* RoomSource = NewObject<UStaticMeshComponent>(RoomActor);
		RoomActor->SetRootComponent(RoomSource);
		RoomSource->SetStaticMesh(Native);
		RoomSource->RegisterComponent();
		UAcAuthoredPropComponent::Attach(*RoomSource, 0x02000719);
		UAcAuthoredPropComponent* RoomOverlay = RoomActor->FindComponentByClass<UAcAuthoredPropComponent>();
		if (RoomOverlay)
		{
			RoomOverlay->PrepareAssets();
			FlushAsyncLoading();
		}
		TArray<TWeakObjectPtr<ULightComponent>> RoomLights;
		Service->AttachSetupLights(RoomActor, 0x02000719, true, &RoomLights, /*bOutdoor*/ false, true);
		UPointLightComponent* RoomLight = RoomLights.Num() == 1 ? Cast<UPointLightComponent>(RoomLights[0].Get()) : nullptr;
		if (TestNotNull(TEXT("Room lamp overlay"), RoomOverlay) && TestNotNull(TEXT("Room lamp light"), RoomLight) &&
			TestTrue(TEXT("Room lamp loads"), RoomOverlay->LoadParts()))
		{
			Service->UpdateSpawnedLights();
			const float RoomNativeIntensity = RoomLight->Intensity;
			const float RoomNativeRadius = RoomLight->AttenuationRadius;
			RetailShape->Set(1, ECVF_SetByConsole);
			RoomOverlay->bApplied = true;
			RoomSource->SetVisibility(false);
			RoomOverlay->Parts[0]->SetVisibility(true);
			Service->UpdateSpawnedLights();
			// A drawn remastered lamp keeps its authored room light under retail's room lighting.
			TestTrue(TEXT("Room lamp is softened from its native policy"),
				FMath::IsNearlyEqual(RoomLight->Intensity, RoomNativeIntensity * .38f));
			TestTrue(TEXT("Room lamp pool is halved"), FMath::IsNearlyEqual(RoomLight->AttenuationRadius, RoomNativeRadius * .5f));
			TestEqual(TEXT("Room lamp falloff"), RoomLight->LightFalloffExponent, 2.f);
		}
		if (RoomOverlay) { RoomOverlay->DestroyComponent(); }
	}
	IConsoleVariable* Scale = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.LightIntensityScaleOutdoor"));
	const float OldScale = Scale->GetFloat();
	const EConsoleVariableFlags OldPriority = static_cast<EConsoleVariableFlags>(Scale->GetFlags() & ECVF_SetByMask);
	ON_SCOPE_EXIT
	{
		if (OldPriority == ECVF_SetByConsole) { Scale->Set(*FString::Printf(TEXT("%.9g"), OldScale), ECVF_SetByConsole); }
		else { Scale->Unset(ECVF_SetByConsole); }
	};
	Scale->Set(6.f, ECVF_SetByConsole);
	Service->UpdateSpawnedLights();
	const float Updated = Light->Intensity;
	Service->UpdateSpawnedLights();
	TestEqual(TEXT("Repeated refresh cannot compound the reduction"), Light->Intensity, Updated);
	TestTrue(TEXT("Live intensity policy survives"), FMath::IsNearlyEqual(Updated, 600.f));
	Light->SetVisibility(false);
	Service->UpdateSpawnedLights();
	TestFalse(TEXT("Native extinguish state survives"), Light->IsVisible());
	Light->SetVisibility(true);
	Overlay->Restore();
	Scale->Set(OldScale, ECVF_SetByConsole);
	Service->UpdateSpawnedLights();
	TestTrue(TEXT("Classic restores native emitter"), Light->GetRelativeLocation().Equals(NativeLocation));
	TestTrue(TEXT("Classic restores native color"), Light->GetLightColor().Equals(NativeColor));
	TestTrue(TEXT("Classic restores native intensity"), FMath::IsNearlyEqual(Light->Intensity, NativeIntensity));
	TestEqual(TEXT("Classic restores native range"), Light->AttenuationRadius, NativeRadius);
	TestEqual(TEXT("Classic restores native source radius"), Light->SourceRadius, NativeSourceRadius);
	TestTrue(TEXT("Native shell is restored"), Source->IsVisible() && Source->GetStaticMesh() == Native);
	TestEqual(TEXT("Native collision never changed"), Source->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
	Overlay->DestroyComponent();
	return true;
}
#endif
