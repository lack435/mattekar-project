#include "AcWorldStreamerTick.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWorldStreamerPortalBudgetTest,
	"Mattekar.Streaming.Portal.SpawnBudget",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWorldStreamerPortalBudgetTest::RunTest(const FString&)
{
	using AcWorldStreamerPrivate::PortalSpawnBudgetMs;
	TestEqual(TEXT("a fresh hold keeps the smooth slice"), PortalSpawnBudgetMs(0.5f, 1.0), 0.5f);
	TestEqual(TEXT("short of the catch-up it stays smooth"), PortalSpawnBudgetMs(0.5f, 11.9), 0.5f);
	TestEqual(TEXT("a long hold catches up"), PortalSpawnBudgetMs(0.5f, 12.0), 2.0f);
	TestEqual(TEXT("a larger tuned slice is never lowered"), PortalSpawnBudgetMs(3.0f, 20.0), 3.0f);
	TestEqual(TEXT("an unbounded slice stays unbounded"), PortalSpawnBudgetMs(0.0f, 20.0), 0.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWorldStreamerPortalSharingTest,
	"Mattekar.Streaming.Portal.LayersShareTheTick",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWorldStreamerPortalSharingTest::RunTest(const FString&)
{
	constexpr int32 Terrain = 0, Scene = 1, Scenery = 2, EnvCell = 3;
	constexpr double Slice = 0.5, Tolerance = 1.0e-9;
	FAcPortalLayerUse OnlyScene;
	OnlyScene.bWantsMore[Scene] = true;

	FStreamSpawnBudget Alone(Slice, true, 0, 100.0);
	Alone.Share(OnlyScene);
	TestEqual(TEXT("a layer with work left over from its last slice may use every idle layer's"), Alone.BeginLayer(Scene, 100.0), 102.0, Tolerance);
	TestFalse(TEXT("it stops when the total is spent"), Alone.CanAdvance(Scene, 102.0, 1, 102.0));
	Alone.EndLayer(Scene, 102.0);
	TestTrue(TEXT("a layer that ran out asks for more next tick"), Alone.GetUse().bWantsMore[Scene]);
	TestEqual(TEXT("one that did not keeps its own slice"), Alone.BeginLayer(EnvCell, 102.0), 102.5, Tolerance);

	FAcPortalLayerUse Busy = OnlyScene;
	Busy.bWantsMore[EnvCell] = true;
	Busy.SpentSeconds[Scenery] = 0.2;
	FStreamSpawnBudget Split(Slice, true, 0, 100.0);
	Split.Share(Busy);
	Split.BeginLayer(Terrain, 100.0);
	Split.EndLayer(Terrain, 100.4);
	TestFalse(TEXT("a layer that finished early asks for nothing"), Split.GetUse().bWantsMore[Terrain]);
	TestEqual(TEXT("two unfinished layers split what terrain spent and scenery is expected to spend leave"),
		Split.BeginLayer(Scene, 101.0), 101.7, Tolerance);
	Split.EndLayer(Scene, 101.7);
	Split.BeginLayer(Scenery, 102.0);
	Split.EndLayer(Scenery, 102.2);
	TestEqual(TEXT("the later one gets its half"), Split.BeginLayer(EnvCell, 103.0), 103.7, Tolerance);

	FAcPortalLayerUse Everyone;
	for (bool& bWants : Everyone.bWantsMore) { bWants = true; }
	FStreamSpawnBudget Full(Slice, true, 0, 100.0);
	Full.Share(Everyone);
	Full.BeginLayer(Terrain, 100.0);
	Full.EndLayer(Terrain, 101.5);
	TestEqual(TEXT("one long item never costs the next layer its own slice"), Full.BeginLayer(Scene, 102.0), 102.5, Tolerance);

	FStreamSpawnBudget Unshared(Slice, true, 0, 100.0);
	TestEqual(TEXT("once the destination is ready each layer keeps to its slice"), Unshared.BeginLayer(Scene, 100.0), 100.5, Tolerance);

	FStreamSpawnBudget Unbounded(0.0, true, 0, 100.0);
	Unbounded.BeginLayer(Scene, 100.0);
	Unbounded.EndLayer(Scene, 101.0);
	TestFalse(TEXT("an unbounded layer never runs out"), Unbounded.GetUse().bWantsMore[Scene]);
	return true;
}

#endif
