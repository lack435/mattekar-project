#if WITH_DEV_AUTOMATION_TESTS

#include "AcDistanceFieldRebuild.h"
#include "Containers/Ticker.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDistanceFieldRebuildTest,
	"Mattekar.Streaming.Portal.ArrivalRebuildsDistanceFieldOnce",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDistanceFieldRebuildTest::RunTest(const FString&)
{
	AcDistanceFieldRebuild::Shutdown();
	const int32 Start = AcDistanceFieldRebuild::GetRebuildCount();
	const auto Tick = [](float Seconds) { FTSTicker::GetCoreTicker().Tick(Seconds); };
	const auto Rebuilds = [Start]() { return AcDistanceFieldRebuild::GetRebuildCount() - Start; };

	AcDistanceFieldRebuild::RequestForArrival();
	Tick(0.3f);
	TestEqual(TEXT("The finer fields get time to load first"), Rebuilds(), 0);
	Tick(0.4f);
	TestEqual(TEXT("An arrival rebuilds while the tunnel still covers the view"), Rebuilds(), 1);

	// A first visit: a block's field every half second for ten seconds.
	for (int32 Block = 0; Block < 20; ++Block)
	{
		AcDistanceFieldRebuild::RequestForLateField();
		Tick(0.5f);
	}
	const int32 DuringBurst = Rebuilds() - 1;
	TestTrue(TEXT("Late fields keep the gap between rebuilds"), DuringBurst <= 2);
	Tick(10.0f);
	TestTrue(TEXT("The last late field is not forgotten"), Rebuilds() - 1 > DuringBurst || DuringBurst == 0);
	const int32 AfterBurst = Rebuilds();
	Tick(10.0f);
	TestEqual(TEXT("Nothing pending, nothing rebuilt"), Rebuilds(), AfterBurst);

	AcDistanceFieldRebuild::RequestForLateField();
	Tick(1.0f);
	AcDistanceFieldRebuild::RequestForLateField();
	AcDistanceFieldRebuild::RequestForArrival();
	Tick(1.0f);
	TestEqual(TEXT("An arrival does not wait for the gap"), Rebuilds(), AfterBurst + 2);
	Tick(10.0f);
	TestEqual(TEXT("An arrival serves the fields that came before it"), Rebuilds(), AfterBurst + 2);

	AcDistanceFieldRebuild::RequestForArrival();
	Tick(0.3f);
	AcDistanceFieldRebuild::RequestForLateField();
	Tick(0.4f);
	Tick(4.0f);
	TestEqual(TEXT("A field too recent for the arrival's rebuild keeps the gap from it"), Rebuilds(), AfterBurst + 3);
	Tick(1.5f);
	TestEqual(TEXT("and then gets its own"), Rebuilds(), AfterBurst + 4);

	AcDistanceFieldRebuild::RequestForArrival();
	AcDistanceFieldRebuild::Shutdown();
	Tick(5.0f);
	TestEqual(TEXT("A shutdown drops the pending rebuild"), Rebuilds(), AfterBurst + 4);
	return true;
}

#endif
