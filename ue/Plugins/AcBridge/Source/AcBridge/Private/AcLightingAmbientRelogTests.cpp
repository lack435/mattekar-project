#if WITH_DEV_AUTOMATION_TESTS

#include "AcLightingController.h"
#include "AcWeatherDomain.h"
#include "Components/SkyLightComponent.h"
#include "Engine/SkyLight.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Util/AcConsoleVariableOverride.h"
#include "ac_bridge_protocol.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLightingAmbientRelogTest,
	"Mattekar.Rendering.Lighting.AmbientRelog",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLightingAmbientRelogTest::RunTest(const FString&)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("world"), World))
	{
		return false;
	}
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	UAcLightingController* Lighting = NewObject<UAcLightingController>();
	ON_SCOPE_EXIT { Lighting->Deinitialize(); };
	ASkyLight* SkyActor = World->SpawnActor<ASkyLight>();
	if (!TestNotNull(TEXT("sky light"), SkyActor))
	{
		return false;
	}
	Lighting->SkyLights.Add(SkyActor);
	USkyLightComponent* Sky = SkyActor->GetLightComponent();
	Sky->SetLightColor(FLinearColor(0.1f, 0.2f, 0.3f));
	Sky->SetIntensity(0.25f);
	const FLinearColor FallbackColor = Sky->GetLightColor();

	const FAcWeatherLightingOverlay Clear;
	const AcLighting Missing{};
	Lighting->UpdateAcLighting(true);
	Lighting->UpdateAcSun(Missing, true, Clear, 0.0f);
	Lighting->OnBridgeLost();
	Lighting->UpdateAcSun(Missing, true, Clear, 0.0f);
	TestTrue(TEXT("teardown with no client lighting keeps the existing SkyLight color"),
		Sky->GetLightColor().Equals(FallbackColor));
	TestEqual(TEXT("re-entry with no client lighting keeps the existing SkyLight intensity"), Sky->Intensity, 0.25f);

	FAcConsoleVariableOverride WorldAmbientScale;
	if (!TestTrue(TEXT("world ambient scale is available"), WorldAmbientScale.Apply(TEXT("ac.WorldAmbientScale"), TEXT("0.75"))))
	{
		return false;
	}
	ON_SCOPE_EXIT { WorldAmbientScale.Restore(); };
	const FLinearColor ClientColor(0.25f, 0.3f, 0.4f);
	FAcWeatherLightingOverlay Weather;
	Weather.SkylightMultiplier = 0.5f;
	Lighting->UpdateWorldAmbientSkyLight(ClientColor, 0.0f, false, Weather);
	const FLinearColor AppliedClientColor = Sky->GetLightColor();
	TestEqual(TEXT("the valid baseline is dimmed by weather"), Sky->Intensity, 0.375f);
	Lighting->UpdateAcLighting(false);
	Lighting->OnBridgeLost();
	TestTrue(TEXT("restoring the weather-free baseline keeps the client color"), Sky->GetLightColor().Equals(AppliedClientColor));
	TestEqual(TEXT("an indoor/outdoor edge leaves the last valid baseline available for teardown"), Sky->Intensity, 0.75f);

	WorldAmbientScale.Set(TEXT("0"));
	Lighting->UpdateWorldAmbientSkyLight(ClientColor, 0.0f, false, Clear);
	Sky->SetIntensity(0.25f);
	Lighting->OnBridgeLost();
	TestEqual(TEXT("zero intensity is a valid client baseline"), Sky->Intensity, 0.0f);
	return true;
}

#endif
