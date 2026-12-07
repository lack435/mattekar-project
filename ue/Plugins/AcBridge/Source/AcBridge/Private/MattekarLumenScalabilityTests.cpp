#if WITH_DEV_AUTOMATION_TESTS

#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Scalability.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMattekarLumenHistoryScalabilityTest,
	"Mattekar.Settings.Lumen.HistoryDoesNotDependOnPreviousTier",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarLumenHistoryScalabilityTest::RunTest(const FString&)
{
	IConsoleVariable* History = IConsoleManager::Get().FindConsoleVariable(
		TEXT("r.Lumen.ScreenProbeGather.Temporal.MaxFramesAccumulated"));
	if (!TestNotNull(TEXT("Lumen history control exists"), History))
	{
		return false;
	}
	const Scalability::FQualityLevels Original = Scalability::GetQualityLevels();
	const float OriginalHistory = History->GetFloat();
	Scalability::FQualityLevels Quality = Original;
	for (const int32 Tier : {0, 1})
	{
		// Model a fresh renderer's constructor value before applying the lower tier.
		History->Set(10.0f, ECVF_SetByScalability);
		Quality.GlobalIlluminationQuality = Tier;
		Scalability::SetQualityLevels(Quality, true);
		const float ColdHistory = History->GetFloat();

		Quality.GlobalIlluminationQuality = 2;
		Scalability::SetQualityLevels(Quality, true);
		Quality.GlobalIlluminationQuality = Tier;
		Scalability::SetQualityLevels(Quality, true);
		TestEqual(*FString::Printf(TEXT("GI tier %d has the same history after High as on launch"), Tier),
			History->GetFloat(), ColdHistory);
	}
	Scalability::SetQualityLevels(Original, true);
	History->Set(OriginalHistory, ECVF_SetByScalability);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMattekarLumenLowScalabilityTest,
	"Mattekar.Settings.Lumen.LowDisablesIndirectLightingIndependentlyOfShadows",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarLumenLowScalabilityTest::RunTest(const FString&)
{
	IConsoleVariable* IndirectLighting = IConsoleManager::Get().FindConsoleVariable(
		TEXT("r.Lumen.DiffuseIndirect.Allow"));
	IConsoleVariable* Shadows = IConsoleManager::Get().FindConsoleVariable(TEXT("r.ShadowQuality"));
	IConsoleVariable* Reflections = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Lumen.Reflections.Allow"));
	IConsoleVariable* ProbeSpacing = IConsoleManager::Get().FindConsoleVariable(
		TEXT("r.Lumen.ScreenProbeGather.DownsampleFactor"));
	if (!TestNotNull(TEXT("Indirect lighting control exists"), IndirectLighting)
		|| !TestNotNull(TEXT("Shadow control exists"), Shadows)
		|| !TestNotNull(TEXT("Reflection control exists"), Reflections)
		|| !TestNotNull(TEXT("Probe spacing control exists"), ProbeSpacing))
	{
		return false;
	}
	const Scalability::FQualityLevels Original = Scalability::GetQualityLevels();
	Scalability::FQualityLevels Quality = Original;
	Quality.ShadowQuality = 1;
	Quality.ReflectionQuality = 0;
	for (const int32 Tier : {1, 0, 1})
	{
		Quality.GlobalIlluminationQuality = Tier;
		Scalability::SetQualityLevels(Quality, true);
		TestEqual(TEXT("Only GI Low disables diffuse indirect lighting"), IndirectLighting->GetInt(), Tier);
		TestTrue(TEXT("Medium shadows remain enabled with either GI tier"), Shadows->GetInt() > 0);
		TestEqual(TEXT("Reflection quality request is retained with either GI tier"), Reflections->GetInt(), 1);
		TestEqual(TEXT("Medium restores dense probes after Low"), ProbeSpacing->GetInt(), Tier == 0 ? 32 : 8);
	}
	Quality.GlobalIlluminationQuality = 0;
	Quality.ShadowQuality = 0;
	Scalability::SetQualityLevels(Quality, true);
	TestEqual(TEXT("Low shadows disable shadows independently"), Shadows->GetInt(), 0);
	TestEqual(TEXT("Changing shadows leaves Low GI off"), IndirectLighting->GetInt(), 0);
	Scalability::SetQualityLevels(Original, true);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMattekarLumenNearFieldScalabilityTest,
	"Mattekar.Settings.Lumen.NearFieldTracingAtEveryTier",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarLumenNearFieldScalabilityTest::RunTest(const FString&)
{
	// #4135: screen traces draw a dark rim round thin pieces near walls, so every GI tier turns them
	// off, including after a live change from another tier. Without them a building's street wall
	// drew its interior as a dark blotch, so every tier also starts diffuse traces off the surface.
	IConsoleVariable* ScreenTraces = IConsoleManager::Get().FindConsoleVariable(
		TEXT("r.Lumen.ScreenProbeGather.ScreenTraces"));
	IConsoleVariable* MinTraceDistance = IConsoleManager::Get().FindConsoleVariable(
		TEXT("r.Lumen.DiffuseIndirect.MinTraceDistance"));
	if (!TestNotNull(TEXT("Screen trace control exists"), ScreenTraces)
		|| !TestNotNull(TEXT("Minimum trace distance control exists"), MinTraceDistance))
	{
		return false;
	}
	const Scalability::FQualityLevels Original = Scalability::GetQualityLevels();
	const int32 OriginalScreenTraces = ScreenTraces->GetInt();
	const float OriginalMinTraceDistance = MinTraceDistance->GetFloat();
	Scalability::FQualityLevels Quality = Original;
	for (const int32 Tier : {0, 1, 2, 3, 4, 2, 0})
	{
		// Model the engine defaults before the tier applies, as a fresh renderer would have them.
		ScreenTraces->Set(1, ECVF_SetByScalability);
		MinTraceDistance->Set(0.0f, ECVF_SetByScalability);
		Quality.GlobalIlluminationQuality = Tier;
		Scalability::SetQualityLevels(Quality, true);
		TestEqual(*FString::Printf(TEXT("GI tier %d turns screen traces off"), Tier), ScreenTraces->GetInt(), 0);
		TestTrue(*FString::Printf(TEXT("GI tier %d starts diffuse traces off the surface"), Tier),
			MinTraceDistance->GetFloat() > 0.0f);
	}
	Scalability::SetQualityLevels(Original, true);
	ScreenTraces->Set(OriginalScreenTraces, ECVF_SetByScalability);
	MinTraceDistance->Set(OriginalMinTraceDistance, ECVF_SetByScalability);
	return true;
}

#endif
