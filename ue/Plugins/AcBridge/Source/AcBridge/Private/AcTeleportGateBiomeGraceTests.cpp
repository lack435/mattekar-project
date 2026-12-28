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

	Gate->bInboundExitPlaying = true;
	TestTrue(TEXT("compiles that begin on the way out hold nobody"), Gate->ResolvePsoReadiness(5, true, 120.0));
	Gate->bInboundExitPlaying = false;

	Gate->HoldStartSeconds = 150.0;
	TestFalse(TEXT("a slow arrival has its grace too"), Gate->ResolvePsoReadiness(5, true, 173.0));
	TestTrue(TEXT("but opens before the session ends the teleport"), Gate->ResolvePsoReadiness(5, true, 177.5));

	Gate->HoldStartSeconds = 200.0;
	TestFalse(TEXT("a new hold starts a fresh grace"), Gate->ResolvePsoReadiness(5, true, 201.0));
	Gate->bFastHold = true;
	TestTrue(TEXT("a survey tool's fast hold does not wait for compiles"), Gate->ResolvePsoReadiness(5, true, 201.5));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTeleportGateGroundStandInTest,
	"Mattekar.Streaming.Portal.WaitsForStandInGround",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTeleportGateGroundStandInTest::RunTest(const FString&)
{
	UAcTeleportGate* Gate = NewObject<UAcTeleportGate>();
	Gate->HoldStartSeconds = 100.0;
	TestTrue(TEXT("ground everywhere never holds"), Gate->ResolveGroundReadiness(true, true, 101.0));
	TestFalse(TEXT("a stand-in holds while the blocks' own ground compiles"), Gate->ResolveGroundReadiness(true, false, 126.0));
	TestTrue(TEXT("but opens before the session ends the teleport"), Gate->ResolveGroundReadiness(true, false, 127.5));
	TestFalse(TEXT("a hole that nothing fills is never ready"), Gate->ResolveGroundReadiness(false, false, 139.0));

	Gate->bInboundExitPlaying = true;
	TestTrue(TEXT("a block that streams in on the way out holds nobody"), Gate->ResolveGroundReadiness(false, false, 110.0));
	Gate->bInboundExitPlaying = false;
	Gate->bFastHold = true;
	TestTrue(TEXT("a quick hop does not wait for the finished ground"), Gate->ResolveGroundReadiness(true, false, 101.0));
	TestFalse(TEXT("only for some ground"), Gate->ResolveGroundReadiness(false, false, 101.0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTeleportGateOpenPartsTest,
	"Mattekar.Streaming.Portal.UnfinishedRevealNamesOpenParts",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTeleportGateOpenPartsTest::RunTest(const FString&)
{
	constexpr uint8 AllReady = 0xFF;
	constexpr uint8 Window = 1 << 1;
	constexpr uint8 Pipelines = 1 << 7;
	UAcTeleportGate* Gate = NewObject<UAcTeleportGate>();
	Gate->HoldStartSeconds = 100.0;
	TestTrue(TEXT("nothing was checked yet"), Gate->DescribeOpenParts().Contains(TEXT("arrival")));
	Gate->NoteOpenParts(AllReady & ~(Window | Pipelines), 90, 127.0);
	Gate->NoteOpenParts(AllReady & ~Pipelines, 12, 140.0);
	const FString Line = Gate->DescribeOpenParts();
	TestTrue(TEXT("names what is still open"), Line.StartsWith(TEXT("open: pipelines;")));
	TestTrue(TEXT("says when the rest closed"), Line.Contains(TEXT("window +27.0s")) && Line.Contains(TEXT("objects +0.0s")));
	TestTrue(TEXT("counts the pipelines left"), Line.EndsWith(TEXT("12 pipelines compiling")));
	Gate->NoteOpenParts(AllReady & ~(1 << 4), 0, 141.0);
	TestTrue(TEXT("a finished destination has nothing to name"), Gate->DescribeOpenParts().IsEmpty());
	Gate->HoldStartSeconds = 200.0;
	Gate->NoteOpenParts(AllReady & ~Pipelines, 3, 201.0);
	TestTrue(TEXT("a new hold starts over"), Gate->DescribeOpenParts().Contains(TEXT("window +0.0s")));
	Gate->ForgetOpenParts();
	TestTrue(TEXT("a changed destination waits for the arrival"), Gate->DescribeOpenParts().Contains(TEXT("arrival")));
	return true;
}

#endif
