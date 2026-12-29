#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcSetupLightService.h"
#include "Components/PointLightComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/ScopeExit.h"
#include "Util/AcConsoleVariableOverride.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMissileLightShadowTest, "Mattekar.Rendering.MissileLightShadows",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMissileLightShadowTest::RunTest(const FString&)
{
	FAcConsoleVariableOverride Limit;
	FAcConsoleVariableOverride Markers;
	ON_SCOPE_EXIT { Limit.Restore(); Markers.Restore(); };
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	AActor* Actor = World->SpawnActor<AActor>();
	UAcSetupLightService* Service = NewObject<UAcSetupLightService>(Actor);
	// The world has no player, so the service measures from the origin.
	const auto Launch = [Actor, Service](float Distance, bool bVisible = true, bool bMayShadow = true)
	{
		UPointLightComponent* Light = NewObject<UPointLightComponent>(Actor);
		Light->SetMobility(EComponentMobility::Movable);
		Light->RegisterComponent();
		Light->SetWorldLocation(FVector(Distance, 0.0f, 0.0f));
		Light->SetCastShadows(bMayShadow);
		Light->SetVisibility(bVisible);
		Service->LimitMissileShadows({ Light });
		return Light;
	};

	Limit.Apply(TEXT("ac.MissileLightShadows"), TEXT("1"));
	UPointLightComponent* Dark = Launch(50.0f, false);
	UPointLightComponent* Far = Launch(300.0f);
	UPointLightComponent* Near = Launch(100.0f);
	Service->UpdateSpawnedLights();
	TestTrue(TEXT("in a volley only the nearest lit projectile casts shadows"),
		Near->CastShadows && !Far->CastShadows && !Dark->CastShadows);

	Far->SetWorldLocation(FVector(10.0f, 0.0f, 0.0f));
	UPointLightComponent* Later = Launch(20.0f);
	Service->UpdateSpawnedLights();
	TestTrue(TEXT("a shadow does not change hands in flight"), Near->CastShadows && !Far->CastShadows && !Later->CastShadows);

	// A change of the marker policy, like a day-schedule toggle, sets the shadows of a light in flight anew.
	Markers.Apply(TEXT("ac.LightMarkers"), TEXT("1"));
	Service->UpdateSpawnedLights();
	UAcSetupLightService::FSpawnedLight& Entry = Service->SpawnedLights.AddDefaulted_GetRef();
	Entry.Light = Far;
	Entry.bLocal = true;
	Entry.bMarker = true;
	Markers.Apply(TEXT("ac.LightMarkers"), TEXT("2"));
	Service->UpdateSpawnedLights();
	TestFalse(TEXT("a policy change does not give a held light its shadow back at once"), Far->CastShadows);
	Service->UpdateSpawnedLights();
	TestTrue(TEXT("nor when it is decided anew while another holds the only one"), Near->CastShadows && !Far->CastShadows);

	Entry.Light = Near;
	Markers.Apply(TEXT("ac.LightMarkers"), TEXT("1"));
	Service->UpdateSpawnedLights();
	TestFalse(TEXT("a policy without shadows takes the one in use"), Near->CastShadows);
	Markers.Apply(TEXT("ac.LightMarkers"), TEXT("2"));
	Service->UpdateSpawnedLights();
	Service->UpdateSpawnedLights();
	TestTrue(TEXT("and it returns with the policy"), Near->CastShadows && !Far->CastShadows);

	UPointLightComponent* Unshadowed = Launch(5.0f, true, false);
	Entry.Light = Unshadowed;
	Markers.Apply(TEXT("ac.LightMarkers"), TEXT("1"));
	Service->UpdateSpawnedLights();
	Markers.Apply(TEXT("ac.LightMarkers"), TEXT("2"));
	Service->UpdateSpawnedLights();
	Service->UpdateSpawnedLights();
	TestTrue(TEXT("a light launched without a shadow keeps to the limit once it may have one"),
		Near->CastShadows && !Unshadowed->CastShadows);

	// The server's object can stand there with its light for some frames before it first reads as a missile.
	UPointLightComponent* Bolt = NewObject<UPointLightComponent>(Actor);
	Bolt->SetMobility(EComponentMobility::Movable);
	Bolt->RegisterComponent();
	UAcSetupLightService::FSpawnedLight& BoltEntry = Service->SpawnedLights.AddDefaulted_GetRef();
	BoltEntry.Light = Bolt;
	BoltEntry.BaseIntensity = 100.0f;
	BoltEntry.BaseRangeM = 8.0f;
	BoltEntry.bLocal = true;
	bool bApplied = false;
	Service->ApplyMissileRules(false, { Bolt }, bApplied);
	Service->UpdateSpawnedLights();
	TestTrue(TEXT("a light keeps its shadow and highlight until its object flies"),
		!bApplied && Bolt->CastShadows && Bolt->SpecularScale == 1.0f);
	const float Lit = Bolt->Intensity;
	Service->ApplyMissileRules(true, { Bolt }, bApplied);
	Service->UpdateSpawnedLights();
	TestTrue(TEXT("then it leaves no highlight and keeps to the shadow limit, but lights as before"),
		bApplied && !Bolt->CastShadows && Bolt->SpecularScale == 0.0f && Lit > 0.0f && Bolt->Intensity == Lit);
	Bolt->SetSpecularScale(1.0f);
	Service->ApplyMissileRules(true, { Bolt }, bApplied);
	TestEqual(TEXT("the rules are applied once"), Bolt->SpecularScale, 1.0f);
	Bolt->DestroyComponent();

	Near->DestroyComponent();
	UPointLightComponent* Next = Launch(200.0f);
	Service->UpdateSpawnedLights();
	TestTrue(TEXT("the next projectile takes the shadow of one that is gone"), Next->CastShadows && !Far->CastShadows);

	Next->SetVisibility(false);
	UPointLightComponent* Last = Launch(400.0f);
	Service->UpdateSpawnedLights();
	TestTrue(TEXT("a light that goes dark frees its shadow"), Last->CastShadows && !Next->CastShadows);
	Next->SetVisibility(true);
	Service->UpdateSpawnedLights();
	TestTrue(TEXT("and does not take it back when it returns"), Last->CastShadows && !Next->CastShadows);

	Limit.Apply(TEXT("ac.MissileLightShadows"), TEXT("-1"));
	TestTrue(TEXT("-1 leaves every projectile its shadow"), Launch(100.0f)->CastShadows && Launch(200.0f)->CastShadows);
	return true;
}
#endif
