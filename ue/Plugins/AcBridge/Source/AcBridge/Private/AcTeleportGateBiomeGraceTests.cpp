#include "AcTeleportGate.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "Util/AcPlacePipelines.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTeleportGateBiomeGraceTest,
	"Mattekar.Streaming.Portal.BiomeRevealGrace",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTeleportGateBiomeGraceTest::RunTest(const FString&)
{
	UAcTeleportGate* Gate = NewObject<UAcTeleportGate>();
	Gate->HoldStartSeconds = 100.0;
	TestTrue(TEXT("built ground cover is ready"), Gate->ResolveBiomeReadiness(true, true, 101.0));
	TestFalse(TEXT("unbuilt ground cover holds a ready destination"),
		Gate->ResolveBiomeReadiness(false, true, 102.0));
	TestFalse(TEXT("it still holds a few seconds later"), Gate->ResolveBiomeReadiness(false, true, 106.0));
	TestFalse(TEXT("the grace does not run while the rest of the destination streams"),
		Gate->ResolveBiomeReadiness(false, false, 109.0));
	TestFalse(TEXT("the grace restarts once the rest is ready"), Gate->ResolveBiomeReadiness(false, true, 110.0));
	TestFalse(TEXT("short of the grace it holds"), Gate->ResolveBiomeReadiness(false, true, 119.0));
	TestTrue(TEXT("a tier that never builds releases after the grace"),
		Gate->ResolveBiomeReadiness(false, true, 120.5));
	TestTrue(TEXT("and stays released"), Gate->ResolveBiomeReadiness(false, true, 121.0));

	Gate->HoldStartSeconds = 200.0;
	TestFalse(TEXT("a new hold starts a fresh grace"), Gate->ResolveBiomeReadiness(false, true, 201.0));
	TestTrue(TEXT("ground cover finishing inside the grace releases at once"),
		Gate->ResolveBiomeReadiness(true, true, 202.0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTeleportGatePsoDrainTest,
	"Mattekar.Streaming.Portal.PsoDrainGrace",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTeleportGatePsoDrainTest::RunTest(const FString&)
{
	UAcTeleportGate* Gate = NewObject<UAcTeleportGate>();
	Gate->HoldStartSeconds = 100.0;
	TestTrue(TEXT("no compiles in flight is ready"), Gate->ResolvePsoReadiness(0, true, 101.0));
	TestFalse(TEXT("compiles in flight hold a ready destination"), Gate->ResolvePsoReadiness(40, true, 102.0));
	TestFalse(TEXT("the grace does not run while the rest streams"), Gate->ResolvePsoReadiness(40, false, 109.0));
	TestFalse(TEXT("the grace restarts once the rest is ready"), Gate->ResolvePsoReadiness(40, true, 110.0));
	TestFalse(TEXT("short of the grace it holds"), Gate->ResolvePsoReadiness(5, true, 117.0));
	TestTrue(TEXT("compiles that never finish release after the grace"), Gate->ResolvePsoReadiness(5, true, 118.5));
	TestTrue(TEXT("draining inside the grace releases at once"), Gate->ResolvePsoReadiness(0, true, 119.0));

	Gate->HoldStartSeconds = 200.0;
	TestFalse(TEXT("a new hold starts a fresh grace"), Gate->ResolvePsoReadiness(5, true, 201.0));
	Gate->bFastHold = true;
	TestTrue(TEXT("a survey tool's fast hold does not wait for compiles"), Gate->ResolvePsoReadiness(5, true, 201.5));

	Gate->bFastHold = false;
	Gate->HoldStartSeconds = 300.0;
	{
		FAcOtherPipelinesHold Others;
		Others.Update(false, true, 300.0);
		TestFalse(TEXT("what is held back is still to come, though the engine does not count it"),
			Gate->ResolvePsoReadiness(0, true, 301.0));
	}
	TestTrue(TEXT("and is ready once let go"), Gate->ResolvePsoReadiness(0, true, 302.0));
	return true;
}

#endif
