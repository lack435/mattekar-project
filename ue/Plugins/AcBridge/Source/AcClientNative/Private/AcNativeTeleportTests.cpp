#include "AcNativeTeleportHold.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeTeleportHoldTest,
	"Mattekar.NativeCore.Gameplay.PortalSpaceHold",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeTeleportHoldTest::RunTest(const FString& Parameters)
{
	constexpr uint32 FirstCell = 0xC98C0028;
	constexpr uint32 SecondCell = 0xC98C0029;
	FAcNativeTeleportHold Hold;
	TestFalse(TEXT("Idle does not complete a teleport"), Hold.CanComplete(0.0));

	TestTrue(TEXT("A new teleport starts"), Hold.Observe({10, 0}, 1.0));
	TestFalse(TEXT("The same teleport observed again does not start another"), Hold.Observe({10, 0}, 1.5));
	const uint32 First = Hold.GetState().Sequence;
	TestTrue(TEXT("Teleport notice begins cover before its position"), Hold.GetState().bActive);
	TestFalse(TEXT("Cannot accept early readiness"), Hold.RequestReady(First, FirstCell));
	TestFalse(TEXT("No completion deadline without a resolved position"), Hold.CanComplete(100.0));
	TestFalse(TEXT("Its destination arriving does not start another"), Hold.Observe({10, FirstCell}, 101.0));
	TestEqual(TEXT("Destination does not start another transition"), Hold.GetState().Sequence, First);
	TestFalse(TEXT("Local position alone does not complete"), Hold.CanComplete(102.0));
	TestFalse(TEXT("Wrong cell within the same block does not match"), Hold.RequestReady(First, SecondCell));
	TestTrue(TEXT("Matching streamed and revealed destination is accepted"), Hold.RequestReady(First, FirstCell));
	TestTrue(TEXT("Both sides can now complete"), Hold.CanComplete(102.0));

	TestTrue(TEXT("A chained teleport starts"), Hold.Observe({11, 0}, 103.0));
	const uint32 Second = Hold.GetState().Sequence;
	TestNotEqual(TEXT("A chained notice has a new generation"), Second, First);
	Hold.Observe({11, SecondCell}, 105.0);
	TestFalse(TEXT("Old readiness is invalid even for the new cell"), Hold.RequestReady(First, SecondCell));
	Hold.Observe({11, SecondCell}, 130.0);
	TestFalse(TEXT("Chained teleport owns its own readiness"), Hold.CanComplete(130.0));
	TestTrue(TEXT("Chaining and repeats preserve the original deadline"), Hold.CanComplete(131.0));

	Hold.Reset();
	TestFalse(TEXT("Completion stops the presentation hold"), Hold.GetState().bActive);
	TestFalse(TEXT("Completion clears the destination"), Hold.GetState().DestinationCell != 0);
	TestTrue(TEXT("A teleport after completion starts"), Hold.Observe({12, FirstCell}, 132.0));
	TestFalse(TEXT("Independent teleport starts with a fresh deadline"), Hold.CanComplete(133.0));
	TestFalse(TEXT("Previous scene callback cannot release it"), Hold.RequestReady(Second, FirstCell));
	return true;
}
#endif
