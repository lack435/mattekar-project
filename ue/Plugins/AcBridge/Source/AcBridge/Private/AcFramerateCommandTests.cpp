#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcFrameRateDomain.h"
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
	const TOptional<FAcFrameRateReading> Rate = Meter.Sample(0.1875f);
	TestTrue(TEXT("Two unequal frames in a quarter second average eight FPS"), Rate.IsSet() && FMath::IsNearlyEqual(Rate->Rendered, 8.0));
	Meter.Sample(0.125f);
	Meter.Toggle();
	Meter.Toggle();
	const TOptional<FAcFrameRateReading> NewRate = Meter.Sample(0.25f);
	TestTrue(TEXT("Re-enabling starts a fresh sample"), NewRate.IsSet() && FMath::IsNearlyEqual(NewRate->Rendered, 4.0));
	Meter.Reset();
	TestFalse(TEXT("Leaving the world clears the toggle"), Meter.IsEnabled());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGeneratedFrameRateTest,
	"Mattekar.Input.FrameRateGenerated", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGeneratedFrameRateTest::RunTest(const FString& Parameters)
{
	FAcFrameRateMeter Meter;
	Meter.Toggle();
	// Sixteen rendered frames in a quarter second, with what the generator reports for each.
	const auto ReadoutFor = [&Meter](TFunctionRef<int32(int32 Frame)> PresentedAt)
	{
		TOptional<FAcFrameRateReading> Reading;
		for (int32 Frame = 0; Frame < 16; ++Frame)
		{
			Reading = Meter.Sample(1.0f / 64.0f, PresentedAt(Frame));
		}
		return Reading ? UAcFrameRateDomain::ReadoutText(*Reading).ToString() : FString();
	};
	TestEqual(TEXT("Off: the one rate, as before"), ReadoutFor([](int32) { return 1; }), TEXT("64.0 FPS"));
	TestEqual(TEXT("Two shown per rendered frame"), ReadoutFor([](int32) { return 2; }), TEXT("128 FPS (64 rendered)"));
	TestEqual(TEXT("An uneven report averages out"), ReadoutFor([](int32 Frame) { return Frame % 2 ? 3 : 1; }),
		TEXT("128 FPS (64 rendered)"));
	TestEqual(TEXT("Suspended: back to the one rate"), ReadoutFor([](int32) { return 1; }), TEXT("64.0 FPS"));
	TestEqual(TEXT("On but adding nothing (no report)"), ReadoutFor([](int32) { return 0; }), TEXT("64.0 FPS"));
	return true;
}

#endif
