#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcFrameRateMeter.h"
#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFrameratePresentationTest,
	"Mattekar.Input.FrameRateDisplay", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFrameratePresentationTest::RunTest(const FString& Parameters)
{
	FAcFrameRateMeter Meter;
	TestFalse(TEXT("The session starts hidden"), Meter.IsEnabled());
	TestFalse(TEXT("Hidden frames are ignored"), Meter.Sample(0.25f).IsSet());
	Meter.Toggle();
	TestTrue(TEXT("A request enables the display"), Meter.IsEnabled());
	TestFalse(TEXT("A short frame waits for the display interval"), Meter.Sample(0.0625f).IsSet());
	TestFalse(TEXT("Invalid deltas are ignored"), Meter.Sample(std::numeric_limits<float>::quiet_NaN()).IsSet());
	TestFalse(TEXT("Zero deltas are ignored"), Meter.Sample(0.0f).IsSet());
	const TOptional<double> Rate = Meter.Sample(0.1875f);
	TestTrue(TEXT("Two unequal frames in a quarter second average eight FPS"), Rate.IsSet() && FMath::IsNearlyEqual(*Rate, 8.0));
	Meter.Sample(0.125f);
	Meter.Toggle();
	Meter.Toggle();
	const TOptional<double> NewRate = Meter.Sample(0.25f);
	TestTrue(TEXT("Re-enabling starts a fresh sample"), NewRate.IsSet() && FMath::IsNearlyEqual(*NewRate, 4.0));
	Meter.Reset();
	TestFalse(TEXT("Leaving the world clears the toggle"), Meter.IsEnabled());
	return true;
}

#endif
