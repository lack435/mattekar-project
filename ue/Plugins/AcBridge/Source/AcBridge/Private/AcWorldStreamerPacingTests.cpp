#include "AcWorldStreamerTick.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCrossingPacingTest,
	"Mattekar.Streaming.WorldStreamer.CrossingPacing",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCrossingPacingTest::RunTest(const FString&)
{
	using namespace AcWorldStreamerPrivate;
	double Since = 0.0;
	TestFalse(TEXT("a tick that spawned nothing does the work"), ShouldDeferWork(false, false, 10.0, Since));
	TestTrue(TEXT("a tick that spawned leaves it"), ShouldDeferWork(true, false, 11.0, Since));
	TestFalse(TEXT("a loading hold never waits"), ShouldDeferWork(true, true, 11.1, Since));
	TestTrue(TEXT("the wait starts again after the hold"), ShouldDeferWork(true, false, 20.0, Since));
	TestFalse(TEXT("spawning without end does not put it off for ever"),
		ShouldDeferWork(true, false, 20.1 + MaxWorkDeferSeconds, Since));
	TestFalse(TEXT("nor does it start waiting again while it lasts"),
		ShouldDeferWork(true, false, 20.2 + MaxWorkDeferSeconds, Since));
	FStreamSpawnBudget Resting(0.003, false, 1, 45.0);
	TestFalse(TEXT("a budget nothing used leaves time for other work"), Resting.IsBusy());
	Resting.Rest();
	TestTrue(TEXT("a resting budget leaves none"), Resting.IsBusy());
	TestFalse(TEXT("a resting budget spawns nothing"), Resting.CanAdvance(2, Resting.BeginLayer(2, 45.0), 0, 45.0));
	TestEqual(TEXT("the tick after it starts from terrain"), Resting.GetNextSystem(), 0);
	FAcStreamSteadyKey Before;
	Before.bValid = true;
	Before.PlayerLandblock = 0xA9B4;
	FAcStreamSteadyKey After = Before;
	TestFalse(TEXT("staying in a block is no step"), IsStepBetweenSettledWindows(Before, After));
	After.PlayerLandblock = 0xAAB5;
	TestTrue(TEXT("a neighbouring block is one"), IsStepBetweenSettledWindows(Before, After));
	After.bInEnvCell = true;
	TestFalse(TEXT("a room entered with the step loads at once"), IsStepBetweenSettledWindows(Before, After));
	Before.bInEnvCell = true;
	TestFalse(TEXT("as does the next room of a building"), IsStepBetweenSettledWindows(Before, After));
	Before.bInEnvCell = After.bInEnvCell = false;
	Before.bValid = false;
	TestFalse(TEXT("nothing rests while the last window is still building"), IsStepBetweenSettledWindows(Before, After));
	Before.bValid = true;
	After.PlayerLandblock = 0xABB4;
	TestFalse(TEXT("nor after a jump"), IsStepBetweenSettledWindows(Before, After));
	After.PlayerLandblock = 0xAAB4;
	After.bTeleportActive = true;
	TestFalse(TEXT("nor in a teleport"), IsStepBetweenSettledWindows(Before, After));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
