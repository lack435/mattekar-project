#include "AcTeleportGate.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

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

#endif
