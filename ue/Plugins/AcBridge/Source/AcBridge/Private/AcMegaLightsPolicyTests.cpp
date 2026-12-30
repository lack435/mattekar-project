#if WITH_DEV_AUTOMATION_TESTS

#include "AcAssetLibrary.h"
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
#include "Util/AcConsoleVariableOverride.h"

namespace
{
struct FAcSavedConsoleVariable
{
	IConsoleVariable* Variable = nullptr;
	FString Value;
	EConsoleVariableFlags SetBy = ECVF_SetByConstructor;

	explicit FAcSavedConsoleVariable(IConsoleVariable* InVariable)
		: Variable(InVariable)
	{
		if (Variable)
		{
			Value = Variable->GetString();
			SetBy = static_cast<EConsoleVariableFlags>(Variable->GetFlags() & ECVF_SetByMask);
		}
	}

	void Restore() const
	{
		if (!Variable)
		{
			return;
		}
		Variable->Unset(ECVF_SetByConsole);
		if (SetBy > ECVF_SetByScalability)
		{
			Variable->Set(*Value, SetBy);
		}
	}
};
}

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

	// What an 8 GB card (RTX 5050 Laptop) reports.
	AcMegaLightsPolicy::FAvailability EightGigabytes = Capable;
	EightGigabytes.DedicatedVideoMemoryBytes = 7910ull * 1024 * 1024;
	TestTrue(TEXT("An 8 GB GPU qualifies"), AcMegaLightsPolicy::ShouldUse(2, EightGigabytes));

	AcMegaLightsPolicy::FAvailability SixGigabytes = Capable;
	SixGigabytes.DedicatedVideoMemoryBytes = 6 * GiB;
	TestFalse(TEXT("A 6 GB GPU keeps the shadow-map lights"), AcMegaLightsPolicy::ShouldUse(3, SixGigabytes));

	AcMegaLightsPolicy::FAvailability Limit = Capable;
	Limit.DedicatedVideoMemoryBytes = 7 * GiB;
	TestTrue(TEXT("7 GB is enough"), AcMegaLightsPolicy::ShouldUse(2, Limit));
	--Limit.DedicatedVideoMemoryBytes;
	TestFalse(TEXT("Anything under 7 GB is not"), AcMegaLightsPolicy::ShouldUse(2, Limit));

	AcMegaLightsPolicy::FAvailability Unreported = Capable;
	Unreported.DedicatedVideoMemoryBytes = 0;
	TestFalse(TEXT("Unreported video memory keeps the shadow-map lights"),
		AcMegaLightsPolicy::ShouldUse(3, Unreported));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMegaLightsPipelinesTimingTest,
	"Mattekar.Settings.Shadows.MegaLightsPipelinesWaitForThePlace",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMegaLightsPipelinesTimingTest::RunTest(const FString&)
{
	TestFalse(TEXT("Not while the player waits for a place that draws without them"),
		AcMegaLightsPolicy::ShouldPreparePipelines(false, true));
	TestTrue(TEXT("Once the place stands"), AcMegaLightsPolicy::ShouldPreparePipelines(false, false));
	TestTrue(TEXT("At once on the way into a dungeon"), AcMegaLightsPolicy::ShouldPreparePipelines(true, true));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLocalShadowTierTest,
	"Mattekar.Settings.Shadows.MediumAndHighUseSoftLocalShadowsOutdoors",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLocalShadowTierTest::RunTest(const FString&)
{
	IConsoleVariable* RayCount = IConsoleManager::Get().FindConsoleVariable(
		TEXT("r.Shadow.Virtual.SMRT.RayCountLocal"));
	IConsoleVariable* SamplesPerRay = IConsoleManager::Get().FindConsoleVariable(
		TEXT("r.Shadow.Virtual.SMRT.SamplesPerRayLocal"));
	IConsoleVariable* ResolutionBias = IConsoleManager::Get().FindConsoleVariable(
		TEXT("r.Shadow.Virtual.ResolutionLodBiasLocal"));
	if (!TestNotNull(TEXT("Local shadow ray count exists"), RayCount)
		|| !TestNotNull(TEXT("Local shadow samples per ray exists"), SamplesPerRay)
		|| !TestNotNull(TEXT("Local shadow resolution bias exists"), ResolutionBias))
	{
		return false;
	}
	const Scalability::FQualityLevels Original = Scalability::GetQualityLevels();
	const FAcSavedConsoleVariable SavedRayCount(RayCount);
	const FAcSavedConsoleVariable SavedSamplesPerRay(SamplesPerRay);
	const FAcSavedConsoleVariable SavedResolutionBias(ResolutionBias);
	ON_SCOPE_EXIT
	{
		AcMegaLightsPolicy::ApplyDungeonLocalShadows(false);
		Scalability::SetQualityLevels(Original, true);
		SavedRayCount.Restore();
		SavedSamplesPerRay.Restore();
		SavedResolutionBias.Restore();
	};
	RayCount->Unset(ECVF_SetByConsole);
	SamplesPerRay->Unset(ECVF_SetByConsole);
	ResolutionBias->Unset(ECVF_SetByConsole);
	AcMegaLightsPolicy::ApplyDungeonLocalShadows(false);
	Scalability::FQualityLevels Quality = Original;

	Quality.ShadowQuality = 0;
	Scalability::SetQualityLevels(Quality, true);
	TestEqual(TEXT("Low stays hard"), RayCount->GetInt(), 0);

	// Each tier is applied after Ultra, so a stale Ultra value would show.
	for (const int32 Tier : {1, 2})
	{
		Quality.ShadowQuality = 3;
		Scalability::SetQualityLevels(Quality, true);
		Quality.ShadowQuality = Tier;
		Scalability::SetQualityLevels(Quality, true);
		TestEqual(*FString::Printf(TEXT("Shadow tier %d uses 4 local rays"), Tier), RayCount->GetInt(), 4);
		TestEqual(*FString::Printf(TEXT("Shadow tier %d uses 2 samples per ray"), Tier), SamplesPerRay->GetInt(), 2);
		TestEqual(*FString::Printf(TEXT("Shadow tier %d keeps its resolution bias"), Tier),
			ResolutionBias->GetFloat(), Tier == 1 ? 1.0f : 0.0f);
	}
	Quality.ShadowQuality = 3;
	Scalability::SetQualityLevels(Quality, true);
	TestEqual(TEXT("Ultra keeps 8 local rays"), RayCount->GetInt(), 8);
	TestEqual(TEXT("Ultra keeps 4 samples per ray"), SamplesPerRay->GetInt(), 4);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonLocalShadowPolicyTest,
	"Mattekar.Settings.Shadows.DungeonLocalShadowPolicy",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDungeonLocalShadowPolicyTest::RunTest(const FString&)
{
	// Pure decision table: (ShadowQuality, bInDungeon, bMegaLightsActive) -> hard local shadows.
	for (const int32 Tier : {0, 1, 2, 3})
	{
		TestFalse(*FString::Printf(TEXT("Outdoors tier %d never forces hard local shadows"), Tier),
			AcMegaLightsPolicy::ShouldUseHardDungeonLocalShadows(Tier, false, false));
		TestFalse(*FString::Printf(TEXT("Outdoors tier %d with MegaLights never forces hard local shadows"), Tier),
			AcMegaLightsPolicy::ShouldUseHardDungeonLocalShadows(Tier, false, true));
	}
	TestFalse(TEXT("Low dungeon is untouched"), AcMegaLightsPolicy::ShouldUseHardDungeonLocalShadows(0, true, false));
	TestTrue(TEXT("Medium dungeon without MegaLights uses hard local shadows"),
		AcMegaLightsPolicy::ShouldUseHardDungeonLocalShadows(1, true, false));
	TestTrue(TEXT("High dungeon without MegaLights uses hard local shadows"),
		AcMegaLightsPolicy::ShouldUseHardDungeonLocalShadows(2, true, false));
	TestFalse(TEXT("High dungeon with MegaLights keeps soft local shadows"),
		AcMegaLightsPolicy::ShouldUseHardDungeonLocalShadows(2, true, true));
	TestFalse(TEXT("Ultra dungeon without MegaLights stays untouched"),
		AcMegaLightsPolicy::ShouldUseHardDungeonLocalShadows(3, true, false));
	TestFalse(TEXT("Ultra dungeon with MegaLights stays untouched"),
		AcMegaLightsPolicy::ShouldUseHardDungeonLocalShadows(3, true, true));

	IConsoleVariable* RayCount = IConsoleManager::Get().FindConsoleVariable(
		TEXT("r.Shadow.Virtual.SMRT.RayCountLocal"));
	IConsoleVariable* SamplesPerRay = IConsoleManager::Get().FindConsoleVariable(
		TEXT("r.Shadow.Virtual.SMRT.SamplesPerRayLocal"));
	IConsoleVariable* ResolutionBias = IConsoleManager::Get().FindConsoleVariable(
		TEXT("r.Shadow.Virtual.ResolutionLodBiasLocal"));
	if (!TestNotNull(TEXT("RayCount exists"), RayCount)
		|| !TestNotNull(TEXT("SamplesPerRay exists"), SamplesPerRay)
		|| !TestNotNull(TEXT("ResolutionBias exists"), ResolutionBias))
	{
		return false;
	}
	const Scalability::FQualityLevels Original = Scalability::GetQualityLevels();
	const FAcSavedConsoleVariable SavedRayCount(RayCount);
	const FAcSavedConsoleVariable SavedSamplesPerRay(SamplesPerRay);
	const FAcSavedConsoleVariable SavedResolutionBias(ResolutionBias);
	ON_SCOPE_EXIT
	{
		AcMegaLightsPolicy::ApplyDungeonLocalShadows(false);
		Scalability::SetQualityLevels(Original, true);
		SavedRayCount.Restore();
		SavedSamplesPerRay.Restore();
		SavedResolutionBias.Restore();
	};
	RayCount->Unset(ECVF_SetByConsole);
	SamplesPerRay->Unset(ECVF_SetByConsole);
	ResolutionBias->Unset(ECVF_SetByConsole);

	const auto SetTier = [&Original](int32 Tier)
	{
		Scalability::FQualityLevels Quality = Original;
		Quality.ShadowQuality = Tier;
		Scalability::SetQualityLevels(Quality, true);
	};

	// Town -> dungeon -> town on Medium and High (without MegaLights): 4 -> 0 -> 4, samples stay 2.
	for (const int32 Tier : {1, 2})
	{
		AcMegaLightsPolicy::ApplyDungeonLocalShadows(false);
		SetTier(Tier);
		TestEqual(*FString::Printf(TEXT("Town tier %d starts soft"), Tier), RayCount->GetInt(), 4);
		TestEqual(*FString::Printf(TEXT("Town tier %d samples"), Tier), SamplesPerRay->GetInt(), 2);

		AcMegaLightsPolicy::ApplyDungeonLocalShadows(
			AcMegaLightsPolicy::ShouldUseHardDungeonLocalShadows(Tier, true, false));
		TestEqual(*FString::Printf(TEXT("Dungeon tier %d falls back to hard"), Tier), RayCount->GetInt(), 0);
		TestEqual(*FString::Printf(TEXT("Dungeon tier %d keeps 2 samples (same shader/PSO)"), Tier),
			SamplesPerRay->GetInt(), 2);

		AcMegaLightsPolicy::ApplyDungeonLocalShadows(
			AcMegaLightsPolicy::ShouldUseHardDungeonLocalShadows(Tier, false, false));
		TestEqual(*FString::Printf(TEXT("Returning to town tier %d restores 4 rays"), Tier), RayCount->GetInt(), 4);
	}

	// Quality changes and MegaLights toggles inside a dungeon land on the right value.
	SetTier(1);
	AcMegaLightsPolicy::ApplyDungeonLocalShadows(
		AcMegaLightsPolicy::ShouldUseHardDungeonLocalShadows(1, true, false));
	TestEqual(TEXT("Medium dungeon starts hard"), RayCount->GetInt(), 0);
	SetTier(3);
	AcMegaLightsPolicy::ApplyDungeonLocalShadows(
		AcMegaLightsPolicy::ShouldUseHardDungeonLocalShadows(3, true, false));
	TestEqual(TEXT("Switching to Ultra in a dungeon restores 8 rays"), RayCount->GetInt(), 8);
	SetTier(2);
	AcMegaLightsPolicy::ApplyDungeonLocalShadows(
		AcMegaLightsPolicy::ShouldUseHardDungeonLocalShadows(2, true, false));
	TestEqual(TEXT("High dungeon without MegaLights is hard"), RayCount->GetInt(), 0);
	AcMegaLightsPolicy::ApplyDungeonLocalShadows(
		AcMegaLightsPolicy::ShouldUseHardDungeonLocalShadows(2, true, true));
	TestEqual(TEXT("High dungeon with MegaLights turns soft back on"), RayCount->GetInt(), 4);
	AcMegaLightsPolicy::ApplyDungeonLocalShadows(
		AcMegaLightsPolicy::ShouldUseHardDungeonLocalShadows(2, true, false));
	TestEqual(TEXT("MegaLights turning off returns High dungeon to hard"), RayCount->GetInt(), 0);
	AcMegaLightsPolicy::ApplyDungeonLocalShadows(false);

	// A user or tester console override always wins across dungeon entry and exit.
	SetTier(2);
	RayCount->Set(6, ECVF_SetByConsole);
	AcMegaLightsPolicy::ApplyDungeonLocalShadows(true);
	TestEqual(TEXT("Console value wins on dungeon entry"), RayCount->GetInt(), 6);
	AcMegaLightsPolicy::ApplyDungeonLocalShadows(false);
	TestEqual(TEXT("Console value stays after dungeon exit"), RayCount->GetInt(), 6);
	RayCount->Unset(ECVF_SetByConsole);
	TestEqual(TEXT("Unsetting console falls back to scalability 4"), RayCount->GetInt(), 4);

	// Console override set while already inside a dungeon wins and survives exit.
	AcMegaLightsPolicy::ApplyDungeonLocalShadows(true);
	TestEqual(TEXT("Dungeon override active before console edit"), RayCount->GetInt(), 0);
	RayCount->Set(2, ECVF_SetByConsole);
	TestEqual(TEXT("Console value wins inside dungeon"), RayCount->GetInt(), 2);
	AcMegaLightsPolicy::ApplyDungeonLocalShadows(false);
	TestEqual(TEXT("Console value survives dungeon exit"), RayCount->GetInt(), 2);
	RayCount->Unset(ECVF_SetByConsole);

	// Character select's 7/8/0 override and leaving character select straight into a dungeon.
	SetTier(1);
	FAcConsoleVariableOverride SceneRay;
	FAcConsoleVariableOverride SceneSamples;
	FAcConsoleVariableOverride SceneBias;
	SceneRay.Apply(TEXT("r.Shadow.Virtual.SMRT.RayCountLocal"), TEXT("7"));
	SceneSamples.Apply(TEXT("r.Shadow.Virtual.SMRT.SamplesPerRayLocal"), TEXT("8"));
	SceneBias.Apply(TEXT("r.Shadow.Virtual.ResolutionLodBiasLocal"), TEXT("0"));
	TestEqual(TEXT("Character select ray count"), RayCount->GetInt(), 7);
	TestEqual(TEXT("Character select samples"), SamplesPerRay->GetInt(), 8);
	TestEqual(TEXT("Character select resolution bias"), ResolutionBias->GetFloat(), 0.0f);

	// Leaving character select straight into a Medium dungeon: restore scene override, then apply dungeon rule.
	SceneRay.Restore();
	SceneSamples.Restore();
	SceneBias.Restore();
	AcMegaLightsPolicy::ApplyDungeonLocalShadows(
		AcMegaLightsPolicy::ShouldUseHardDungeonLocalShadows(1, true, false));
	TestEqual(TEXT("Entering Medium dungeon from character select lands on 0 rays"), RayCount->GetInt(), 0);
	TestEqual(TEXT("Entering Medium dungeon from character select restores 2 samples"), SamplesPerRay->GetInt(), 2);
	TestEqual(TEXT("Entering Medium dungeon from character select restores Medium bias"), ResolutionBias->GetFloat(), 1.0f);

	// Logging out of a dungeon clears the dungeon override before character select, and re-entering town lands on 4.
	AcMegaLightsPolicy::ApplyDungeonLocalShadows(false);
	SceneRay.Apply(TEXT("r.Shadow.Virtual.SMRT.RayCountLocal"), TEXT("7"));
	TestEqual(TEXT("Character select after dungeon logout uses 7"), RayCount->GetInt(), 7);
	SceneRay.Restore();
	TestEqual(TEXT("Entering town after character select lands on 4"), RayCount->GetInt(), 4);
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
	const FAcSavedConsoleVariable SavedRayCount(RayCount);
	const FAcSavedConsoleVariable SavedShadowGate(ShadowGate);
	const Scalability::FQualityLevels OriginalQuality = Scalability::GetQualityLevels();
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	ON_SCOPE_EXIT
	{
		AcMegaLightsPolicy::ApplyDungeonLocalShadows(false);
		Scalability::SetQualityLevels(OriginalQuality, true);
		SavedRayCount.Restore();
		SavedShadowGate.Restore();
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

	// Runtime town <-> dungeon switch on an already-spawned fixture via UpdateSpawnedLights (#9847).
	RayCount->Unset(ECVF_SetByConsole);
	Scalability::FQualityLevels HighQuality = OriginalQuality;
	HighQuality.ShadowQuality = 2;
	Scalability::SetQualityLevels(HighQuality, true);
	AcMegaLightsPolicy::ApplyDungeonLocalShadows(false);

	UAcAssetLibrary* Assets = NewObject<UAcAssetLibrary>();
	FAcLight NativeLight{};
	NativeLight.Intensity = 100.0f;
	NativeLight.FalloffM = 6.0f;
	NativeLight.Color = FLinearColor(1.0f, 0.8f, 0.5f);
	constexpr uint32 LampSetupId = 0x02009847u;
	Assets->SetupLightDefs.Add(LampSetupId, {NativeLight});
	SetupLights->Initialize(Assets);
	SetupLights->AttachSetupLights(Lamp, LampSetupId, true, nullptr, /*bOutdoor*/ false, /*bFixtureHousing*/ true);
	TestTrue(TEXT("Spawned in town (4 rays): 3 m post keeps its shadow"), Post->CastShadow);
	TestFalse(TEXT("Spawned in town (4 rays): lantern housing stays suppressed"), Lantern->CastShadow);

	AcMegaLightsPolicy::ApplyDungeonLocalShadows(true);
	SetupLights->UpdateSpawnedLights();
	TestFalse(TEXT("Switching to non-MegaLights dungeon (0 rays) suppresses existing 3 m post shadow"), Post->CastShadow);
	TestFalse(TEXT("Lantern housing remains suppressed in dungeon"), Lantern->CastShadow);

	AcMegaLightsPolicy::ApplyDungeonLocalShadows(false);
	SetupLights->UpdateSpawnedLights();
	TestTrue(TEXT("Returning to town (4 rays) restores 3 m post shadow"), Post->CastShadow);
	TestFalse(TEXT("Lantern housing stays suppressed back in town"), Lantern->CastShadow);
	return true;
}

#endif
