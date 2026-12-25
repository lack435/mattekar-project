#if WITH_DEV_AUTOMATION_TESTS

#include "AcMegaLightsPolicy.h"
#include "AcSetupLightService.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Scalability.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMegaLightsPolicyDecisionTest,
	"Mattekar.Settings.Shadows.MegaLightsNeedsHighShadowsRayTracingAndMemory",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMegaLightsPolicyDecisionTest::RunTest(const FString&)
{
	constexpr uint64 GiB = 1024ull * 1024 * 1024;
	AcMegaLightsPolicy::FAvailability Capable;
	Capable.bHardwareRayTracing = true;
	Capable.DedicatedVideoMemoryBytes = 24 * GiB;

	TestFalse(TEXT("Low shadows never use MegaLights"), AcMegaLightsPolicy::ShouldUse(0, Capable));
	TestFalse(TEXT("Medium shadows never use MegaLights"), AcMegaLightsPolicy::ShouldUse(1, Capable));
	TestTrue(TEXT("High shadows use MegaLights on a capable GPU"), AcMegaLightsPolicy::ShouldUse(2, Capable));
	TestTrue(TEXT("Ultra shadows use MegaLights on a capable GPU"), AcMegaLightsPolicy::ShouldUse(3, Capable));

	AcMegaLightsPolicy::FAvailability NoRayTracing = Capable;
	NoRayTracing.bHardwareRayTracing = false;
	TestFalse(TEXT("A GPU without ray tracing keeps the shadow-map lights"),
		AcMegaLightsPolicy::ShouldUse(3, NoRayTracing));

	// The RTX 5050 Laptop that ran out of video memory outdoors reports 7910 MB.
	AcMegaLightsPolicy::FAvailability EightGigabytes = Capable;
	EightGigabytes.DedicatedVideoMemoryBytes = 7910ull * 1024 * 1024;
	TestFalse(TEXT("An 8 GB GPU keeps the shadow-map lights"), AcMegaLightsPolicy::ShouldUse(3, EightGigabytes));

	AcMegaLightsPolicy::FAvailability Unreported = Capable;
	Unreported.DedicatedVideoMemoryBytes = 0;
	TestFalse(TEXT("Unreported video memory keeps the shadow-map lights"),
		AcMegaLightsPolicy::ShouldUse(3, Unreported));

	AcMegaLightsPolicy::FAvailability TenGigabytes = Capable;
	TenGigabytes.DedicatedVideoMemoryBytes = 10 * GiB;
	TestTrue(TEXT("A 10 GB GPU qualifies"), AcMegaLightsPolicy::ShouldUse(2, TenGigabytes));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLocalShadowTierTest,
	"Mattekar.Settings.Shadows.MediumAndHighUseHardLocalShadows",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLocalShadowTierTest::RunTest(const FString&)
{
	IConsoleVariable* RayCount = IConsoleManager::Get().FindConsoleVariable(
		TEXT("r.Shadow.Virtual.SMRT.RayCountLocal"));
	if (!TestNotNull(TEXT("Local shadow ray count exists"), RayCount))
	{
		return false;
	}
	const Scalability::FQualityLevels Original = Scalability::GetQualityLevels();
	Scalability::FQualityLevels Quality = Original;
	// Each tier is applied after Ultra, so a stale soft value would show.
	for (const int32 Tier : {1, 2})
	{
		Quality.ShadowQuality = 3;
		Scalability::SetQualityLevels(Quality, true);
		Quality.ShadowQuality = Tier;
		Scalability::SetQualityLevels(Quality, true);
		TestEqual(*FString::Printf(TEXT("Shadow tier %d gives local lights hard shadows"), Tier), RayCount->GetInt(), 0);
	}
	Quality.ShadowQuality = 3;
	Scalability::SetQualityLevels(Quality, true);
	TestTrue(TEXT("Ultra keeps soft local shadows"), RayCount->GetInt() > 0);
	Scalability::SetQualityLevels(Original, true);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcShadowScreenRayTierTest,
	"Mattekar.Settings.Shadows.OnlyMediumLengthensTheScreenRay",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcShadowScreenRayTierTest::RunTest(const FString&)
{
	IConsoleVariable* RayLength = IConsoleManager::Get().FindConsoleVariable(
		TEXT("r.Shadow.Virtual.ScreenRayLength"));
	if (!TestNotNull(TEXT("Shadow screen ray length exists"), RayLength))
	{
		return false;
	}
	const float OldRayLength = RayLength->GetFloat();
	const EConsoleVariableFlags OldRayLengthFlags = RayLength->GetFlags();
	const Scalability::FQualityLevels Original = Scalability::GetQualityLevels();
	Scalability::FQualityLevels Quality = Original;
	// Each tier is applied after Medium, so a tier that does not restore the engine length would show. Tier 4 is Cine.
	for (const int32 Tier : {0, 2, 3, 4})
	{
		Quality.ShadowQuality = 1;
		Scalability::SetQualityLevels(Quality, true);
		TestTrue(TEXT("Medium lengthens the ray"), RayLength->GetFloat() > 0.03f);
		Quality.ShadowQuality = Tier;
		Scalability::SetQualityLevels(Quality, true);
		TestEqual(*FString::Printf(TEXT("Shadow tier %d keeps the engine length"), Tier), RayLength->GetFloat(), 0.015f);
	}
	Scalability::SetQualityLevels(Original, true);
	RayLength->Set(OldRayLength, ECVF_SetByConsole);
	RayLength->SetFlags(OldRayLengthFlags);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcHardShadowFixtureTest,
	"Mattekar.Settings.Shadows.HardShadowsStopLampPostsShadowingTheirOwnLight",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcHardShadowFixtureTest::RunTest(const FString&)
{
	IConsoleVariable* RayCount = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Shadow.Virtual.SMRT.RayCountLocal"));
	IConsoleVariable* ShadowGate = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.LightFixtureShadowMaxBoundsM"));
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("Ray count exists"), RayCount) || !TestNotNull(TEXT("Fixture gate exists"), ShadowGate)
		|| !TestNotNull(TEXT("Cube mesh loads"), Cube))
	{
		return false;
	}
	const int32 OldRayCount = RayCount->GetInt();
	const float OldShadowGate = ShadowGate->GetFloat();
	const EConsoleVariableFlags OldRayCountFlags = RayCount->GetFlags();
	const EConsoleVariableFlags OldShadowGateFlags = ShadowGate->GetFlags();
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	ON_SCOPE_EXIT
	{
		RayCount->Set(OldRayCount, ECVF_SetByConsole);
		RayCount->SetFlags(OldRayCountFlags);
		ShadowGate->Set(OldShadowGate, ECVF_SetByConsole);
		ShadowGate->SetFlags(OldShadowGateFlags);
		World->DestroyWorld(false);
	};
	ShadowGate->Set(1.5f, ECVF_SetByConsole);

	// A lamp post (about 3 m bounds radius) and the lantern housing on it (under 1 m).
	AActor* Lamp = World->SpawnActor<AActor>();
	UStaticMeshComponent* Post = NewObject<UStaticMeshComponent>(Lamp);
	Lamp->SetRootComponent(Post);
	Post->SetStaticMesh(Cube);
	Post->SetWorldScale3D(FVector(3.5));
	Post->RegisterComponent();
	UStaticMeshComponent* Lantern = NewObject<UStaticMeshComponent>(Lamp);
	Lantern->SetupAttachment(Post);
	Lantern->SetStaticMesh(Cube);
	Lantern->SetWorldScale3D(FVector(1.0));
	Lantern->RegisterComponent();
	TestTrue(TEXT("The post is lamppost-sized"), Post->Bounds.SphereRadius > 150.0f && Post->Bounds.SphereRadius < 400.0f);
	TestTrue(TEXT("The lantern is housing-sized"), Lantern->Bounds.SphereRadius < 150.0f);

	UAcSetupLightService* SetupLights = NewObject<UAcSetupLightService>();
	RayCount->Set(0, ECVF_SetByConsole);
	SetupLights->ApplyFixtureHousingTreatment(Lamp, true);
	TestFalse(TEXT("Hard shadows: the post stops shadowing its own light"), Post->CastShadow);
	TestFalse(TEXT("Hard shadows: the lantern stops shadowing its own light"), Lantern->CastShadow);

	// Back to soft shadows (Ultra): the post casts again, the lantern stays suppressed.
	RayCount->Set(8, ECVF_SetByConsole);
	SetupLights->ApplyFixtureHousingTreatment(Lamp, true);
	TestTrue(TEXT("Soft shadows: the post casts again"), Post->CastShadow);
	TestFalse(TEXT("Soft shadows: the lantern stays suppressed"), Lantern->CastShadow);

	// Unlit, everything the treatment suppressed casts again.
	SetupLights->ApplyFixtureHousingTreatment(Lamp, false);
	TestTrue(TEXT("Unlit: the lantern casts again"), Lantern->CastShadow);
	return true;
}

#endif
