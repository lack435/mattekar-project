#include "AcLowHealthWarningModel.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

// #2400: the low-health warning's pure rules -- the intensity curve, the pulse, the hidden states and the
// easing. No viewport: the domain only paints what these decide.

namespace AcLowHealthWarningTests
{
	using namespace AcLowHealthWarning;

	FInputs InWorld(int32 HealthCurrent, int32 HealthMax = 100)
	{
		FInputs Result;
		Result.bInWorld = true;
		Result.bVitalsValid = true;
		Result.HealthCurrent = HealthCurrent;
		Result.HealthMax = HealthMax;
		return Result;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLowHealthWarningIntensityTest,
	"Mattekar.UI.LowHealthWarning.Intensity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLowHealthWarningIntensityTest::RunTest(const FString&)
{
	using namespace AcLowHealthWarning;
	TestEqual(TEXT("0 at the threshold"), Intensity(0.5f, 0.5f), 0.0f);
	TestEqual(TEXT("0 above the threshold"), Intensity(0.8f, 0.5f), 0.0f);
	TestEqual(TEXT("0 at full health"), Intensity(1.0f, 0.75f), 0.0f);
	TestEqual(TEXT("1 at no health"), Intensity(0.0f, 0.5f), 1.0f);
	TestEqual(TEXT("1 near no health"), Intensity(FullAtHealth, 0.5f), 1.0f);
	TestTrue(TEXT("subtle at 45%"), Intensity(0.45f, 0.5f) > 0.0f && Intensity(0.45f, 0.5f) < 0.1f);
	TestTrue(TEXT("strong under 15%"), Intensity(0.15f, 0.5f) > 0.8f);
	// Monotonic: never rises as health rises, at every threshold the slider offers.
	for (const float Threshold : {0.25f, 0.5f, 0.75f})
	{
		float Previous = Intensity(0.0f, Threshold);
		for (int32 Step = 1; Step <= 100; ++Step)
		{
			const float Health = Step / 100.0f;
			const float Current = Intensity(Health, Threshold);
			if (Current > Previous)
			{
				AddError(FString::Printf(TEXT("intensity rose from %.3f to %.3f at %.2f health (threshold %.2f)"),
					Previous, Current, Health, Threshold));
				break;
			}
			Previous = Current;
		}
	}
	TestEqual(TEXT("health share clamps an overheal"), HealthFraction(150, 100), 1.0f);
	TestEqual(TEXT("no max is no health share"), HealthFraction(10, 0), 0.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLowHealthWarningPulseTest,
	"Mattekar.UI.LowHealthWarning.Pulse",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLowHealthWarningPulseTest::RunTest(const FString&)
{
	using namespace AcLowHealthWarning;
	const double Trough = PulsePeriodSeconds * 0.5;
	TestFalse(TEXT("no pulse at 25%"), IsPulsing(0.25f, false));
	TestFalse(TEXT("no pulse at 40%"), IsPulsing(0.40f, false));
	TestTrue(TEXT("a pulse under 25%"), IsPulsing(0.20f, false));
	TestFalse(TEXT("never with reduced motion"), IsPulsing(0.05f, true));
	TestEqual(TEXT("over 25% the pulse leaves the strength alone"), PulseFactor(0.30f, 1.0f, Trough, false), 1.0f);
	TestEqual(TEXT("reduced motion leaves the strength alone"), PulseFactor(0.05f, 1.0f, Trough, true), 1.0f);
	TestEqual(TEXT("the pulse starts at its crest"), PulseFactor(0.05f, 1.0f, 0.0, false), 1.0f);
	TestEqual(TEXT("at full intensity the trough takes the full depth"), PulseFactor(0.05f, 1.0f, Trough, false),
		1.0f - PulseDepth, 1.0e-4f);
	TestTrue(TEXT("the depth scales with the intensity"),
		PulseFactor(0.05f, 0.5f, Trough, false) > PulseFactor(0.05f, 1.0f, Trough, false));
	TestTrue(TEXT("the pulse ramps in just under 25%"),
		PulseFactor(0.24f, 1.0f, Trough, false) > PulseFactor(0.10f, 1.0f, Trough, false));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLowHealthWarningHiddenStatesTest,
	"Mattekar.UI.LowHealthWarning.HiddenStates",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLowHealthWarningHiddenStatesTest::RunTest(const FString&)
{
	using namespace AcLowHealthWarning;
	using AcLowHealthWarningTests::InWorld;
	TestTrue(TEXT("under the threshold it is active"), Resolve(InWorld(30)) == EMode::Active);
	TestTrue(TEXT("at the threshold it fades out"), Resolve(InWorld(50)) == EMode::FadeOut);
	FInputs Raised = InWorld(60);
	Raised.ThresholdFraction = 0.75f;
	TestTrue(TEXT("the threshold follows the setting"), Resolve(Raised) == EMode::Active);
	TestTrue(TEXT("dead fades out"), Resolve(InWorld(0)) == EMode::FadeOut);
	FInputs Off = InWorld(10);
	Off.bEnabled = false;
	TestTrue(TEXT("switched off fades out"), Resolve(Off) == EMode::FadeOut);
	FInputs NoVitals = InWorld(10);
	NoVitals.bVitalsValid = false;
	TestTrue(TEXT("no valid vitals fades out"), Resolve(NoVitals) == EMode::FadeOut);
	TestTrue(TEXT("no max fades out"), Resolve(InWorld(10, 0)) == EMode::FadeOut);
	FInputs OutOfWorld = InWorld(10);
	OutOfWorld.bInWorld = false;
	TestTrue(TEXT("out of world (and on bridge loss) it is gone"), Resolve(OutOfWorld) == EMode::Hidden);
	FInputs Suppressed = InWorld(10);
	Suppressed.bPresentationSuppressed = true;
	TestTrue(TEXT("Original View or the portal tunnel hide it"), Resolve(Suppressed) == EMode::Hidden);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLowHealthWarningEasingTest,
	"Mattekar.UI.LowHealthWarning.Easing",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLowHealthWarningEasingTest::RunTest(const FString&)
{
	using namespace AcLowHealthWarning;
	const float Frame = 1.0f / 60.0f;
	FState State;
	// One hit from full to 10%: the first frame shows only a sliver, no pop.
	Advance(State, true, Intensity(0.10f, 0.5f), Frame);
	TestTrue(TEXT("one frame fades in only a little"), State.Presence > 0.0f && State.Presence < 0.1f);
	TestTrue(TEXT("one frame eases the intensity in only a little"), State.Intensity < 0.1f);
	TestTrue(TEXT("the first frame's strength is faint"), Opacity(State, 0.10f, 0.0, true) < 0.1f);
	for (int32 Index = 0; Index < 120; ++Index)
	{
		Advance(State, true, Intensity(0.10f, 0.5f), Frame);
	}
	TestEqual(TEXT("two seconds in it is fully present"), State.Presence, 1.0f);
	TestEqual(TEXT("and at its intensity"), State.Intensity, Intensity(0.10f, 0.5f), 0.01f);
	TestTrue(TEXT("a subtle warning still shows"), Opacity(FState{1.0f, 0.0f}, 0.45f, 0.0, true) >= MinimumStrength);
	// Healed: it fades out over FadeOutSeconds, never at once.
	Advance(State, false, 0.0f, Frame);
	TestTrue(TEXT("one frame after a heal it still shows"), State.IsVisible());
	for (int32 Index = 0; Index < 60; ++Index)
	{
		Advance(State, false, 0.0f, Frame);
	}
	TestFalse(TEXT("a second after a heal it is gone"), State.IsVisible());
	TestEqual(TEXT("gone, it forgets its intensity"), State.Intensity, 0.0f);
	TestEqual(TEXT("gone, it paints nothing"), Opacity(State, 0.10f, 0.0, false), 0.0f);
	return true;
}

#endif
