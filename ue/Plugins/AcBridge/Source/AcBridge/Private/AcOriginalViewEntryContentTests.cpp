#include "AcOriginalViewEntryContent.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewEntryContentHoldTest, "AcBridge.OriginalView.EntryContentHold",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewEntryContentHoldTest::RunTest(const FString&)
{
	using namespace AcOriginalView;

	// A cold first frame on generated terrain (#7157): a few tiles, almost no statics and no entities drawn yet.
	const FEntryCoverage Cold{37, 1617, 92, 1624, 0, 314};
	const TCHAR* ColdGap = FindEntryContentGap(Cold);
	TestEqual(TEXT("A cold first frame waits for its landscape"), FString(ColdGap), FString(TEXT("landscape")));
	TestEqual(TEXT("Then for its statics"), FString(FindEntryContentGap({1494, 0, 92, 1624, 0, 314})),
		FString(TEXT("statics")));
	TestEqual(TEXT("Then for its entities"), FString(FindEntryContentGap({1494, 0, 570, 0, 20, 299})),
		FString(TEXT("entities")));
	TestNull(TEXT("A warm frame has no gap"), FindEntryContentGap({1654, 0, 570, 0, 204, 1}));
	TestNull(TEXT("A frame with nothing to draw has no gap"), FindEntryContentGap({}));
	TestNull(TEXT("A frame with half its content drawn has no gap"), FindEntryContentGap({800, 800, 400, 400, 100, 100}));

	// The hold is capped: content that never arrives cannot keep Original View from showing.
	const double Request = 100.0;
	const double Deadline = Request + MaxEntryContentHoldSeconds;
	TestTrue(TEXT("A gap holds the entry before the cap"), ShouldHoldEntryForContent(ColdGap, Request + 0.2, Deadline));
	TestTrue(TEXT("Still just before the cap"), ShouldHoldEntryForContent(ColdGap, Deadline - 0.01, Deadline));
	TestFalse(TEXT("The cap releases a gap that never filled"), ShouldHoldEntryForContent(ColdGap, Deadline, Deadline));
	TestFalse(TEXT("No gap never holds"), ShouldHoldEntryForContent(nullptr, Request, Deadline));
	return true;
}

#endif
