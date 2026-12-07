#include "AcOriginalViewSceneLoss.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewSceneLossGraceTest,
	"Mattekar.OriginalView.SceneLossGrace",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewSceneLossGraceTest::RunTest(const FString& Parameters)
{
	// #5734: a short gap in Original View's scene keeps its last frame; only a lasting one ends it.
	using AcOriginalView::FSceneLossGrace;
	FSceneLossGrace Grace;
	TestFalse(TEXT("a ready scene is not lost"), Grace.Observe(true, false, true, 0.0));
	bool bLost = false;
	for (uint32 Frame = 0; Frame < FSceneLossGrace::GraceFrames; ++Frame)
	{
		bLost |= Grace.Observe(false, true, true, 1.0 + Frame * 0.1);
	}
	TestFalse(TEXT("ten frames inside the grace keep the scene"), bLost);
	TestTrue(TEXT("a loss lasting the grace's time and frames ends it"),
		Grace.Observe(false, true, true, 1.0 + FSceneLossGrace::GraceSeconds));

	Grace.Reset();
	TestFalse(TEXT("one frame of loss"), Grace.Observe(false, true, true, 10.0));
	TestFalse(TEXT("a long hitch alone is not a lasting loss"), Grace.Observe(false, true, true, 15.0));
	TestFalse(TEXT("a ready frame clears the gap"), Grace.Observe(true, false, true, 15.1));
	TestEqual(TEXT("with nothing lost"), Grace.GetLostSeconds(16.0), 0.0);

	TestTrue(TEXT("leaving the world loses the scene at once"), Grace.Observe(false, true, false, 20.0));
	Grace.Reset();
	TestTrue(TEXT("a scene with no target to show is lost at once"), Grace.Observe(false, false, true, 30.0));
	return true;
}

#endif
