#include "AcAuthoredPropComponent.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcAssetLibrary.h"
#include "AcPrimitiveDataSlots.h"
#include "AcSetupLightService.h"
#include "AcWinterRoofSnow.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcViamontianStreetLampTest,
	"Mattekar.Rendering.AuthoredProps.ViamontianStreetLamp",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcViamontianStreetLampTest::RunTest(const FString& Parameters)
{
	constexpr uint32 LampSetup = 0x02001239;
	constexpr uint32 LampCell = 0x32D90035;
	TestTrue(TEXT("No roof slab floats over the lamp"), UAcWinterRoofSnow::WearsNoSlab(LampSetup, LampCell));
	TestFalse(TEXT("A model with no role keeps its slab"), UAcWinterRoofSnow::WearsNoSlab(0x0100067C, LampCell));

	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	GEngine->CreateNewWorldContext(EWorldType::EditorPreview).SetCurrentWorld(World); // the haze asks for the camera
	ON_SCOPE_EXIT
	{
		GEngine->DestroyWorldContext(World);
		World->DestroyWorld(false);
	};
	AActor* Actor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Source);
	Source->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
	Source->RegisterComponent();
	UAcAuthoredPropComponent::Attach(*Source, LampSetup);
	UAcAuthoredPropComponent* Overlay = Actor->FindComponentByClass<UAcAuthoredPropComponent>();
	if (!TestNotNull(TEXT("Lamp owner"), Overlay)) { return false; }

	// As in the world, the light arrives before the meshes have loaded.
	UAcAssetLibrary* Assets = NewObject<UAcAssetLibrary>();
	FAcLight NativeLight{};
	NativeLight.AcOffset = FVector(0, -.695, 3.005);
	NativeLight.Color = FLinearColor(0, 1, 1);
	NativeLight.Intensity = 100;
	NativeLight.FalloffM = 6;
	Assets->SetupLightDefs.Add(LampSetup, {NativeLight});
	UAcSetupLightService* Service = NewObject<UAcSetupLightService>();
	Service->Initialize(Assets);
	TArray<TWeakObjectPtr<ULightComponent>> Lights;
	Service->AttachSetupLights(Actor, LampSetup, true, &Lights, /*bOutdoor*/ true, /*bFixtureHousing*/ true);
	if (!TestEqual(TEXT("The Setup's one light"), Lights.Num(), 1)) { return false; }
	const FLinearColor NativeColor = Lights[0]->GetLightColor();
	const float NativeIntensity = Lights[0]->Intensity;

	Overlay->PrepareAssets();
	FlushAsyncLoading();
	if (!TestTrue(TEXT("Lamp loads"), Overlay->LoadParts()) ||
		!TestEqual(TEXT("A pole and a lantern"), Overlay->Parts.Num(), 2)) { return false; }
	Service->RefreshFixtureHousing(*Actor);
	const auto Glow = [](const UStaticMeshComponent& Part)
	{
		const TArray<float>& Data = Part.GetCustomPrimitiveData().Data;
		return Data.IsEmpty() ? 0.0f : Data[AcPrimitiveDataSlots::FixtureGlow];
	};
	TestTrue(TEXT("The lantern is lit by its light"), Glow(*Overlay->Parts[1]) > 0.0f);
	TestFalse(TEXT("The lantern does not shadow its light"), bool(Overlay->Parts[1]->CastShadow));
	TestEqual(TEXT("The pole never glows"), Glow(*Overlay->Parts[0]), 0.0f);
	// Weather and ground effects write other custom data on the hidden source, which the parts copy.
	Source->SetCustomPrimitiveDataFloat(5, .5f);
	Overlay->Present(0.0f, /*bArt*/ true, /*bEffects*/ true);
	TestEqual(TEXT("The parts follow their source's custom data"), Overlay->Parts[1]->GetCustomPrimitiveData().Data[5], .5f);
	TestTrue(TEXT("The lantern keeps its glow through it"), Glow(*Overlay->Parts[1]) > 0.0f);
	TestTrue(TEXT("The Setup's light keeps its colour and strength"),
		Lights[0]->GetLightColor() == NativeColor && Lights[0]->Intensity == NativeIntensity);
	if (!TestNotNull(TEXT("A haze round the burning lantern"), Overlay->LampHaze.Get())) { return false; }
	TestTrue(TEXT("It shows and stands at the light"), Overlay->LampHaze->IsVisible() &&
		Overlay->LampHaze->GetComponentLocation().Equals(Lights[0]->GetComponentLocation(), .1));
	Overlay->Present(0.0f, /*bArt*/ true, /*bEffects*/ false);
	TestFalse(TEXT("Classic Effects draw retail's own sprite instead"), Overlay->LampHaze->IsVisible());
	Lights[0]->SetVisibility(false);
	Overlay->Present(0.0f, /*bArt*/ true, /*bEffects*/ true);
	TestFalse(TEXT("No haze round a dark lantern"), Overlay->LampHaze->IsVisible());
	Service->ApplyFixtureHousingTreatment(Actor, false);
	TestEqual(TEXT("The lantern goes dark with its light"), Glow(*Overlay->Parts[1]), 0.0f);
	return true;
}
#endif
